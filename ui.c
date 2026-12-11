/*
 * MIA SEQ on a terminal. Eight channels, same clock.
 * The synthesis is engine.c. This file is the grid and the editing.
 */

#include "ui.h"

#include "engine.h"
#include "jamwire.h"

#include <dirent.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 1024
#endif

#define PAGE_LFO 8
#define PAGE_JAM 9
#define PAGE_MIX 10
#define PAGE_HELP 11
#define PAGE_ENV 12
#define PAGE_INS 13
#define PAGE_SCENE 14
#define PAGE_KIT 15
#define PAGE_CHAIN 16
#define PAGE_WAV 17
#define PAGE_SET 18

#define PICK_OPEN 0
#define PICK_SAVE 1
#define PICK_WAV 2
#define PICK_DIR 3
#define PICK_MAX 400

#define ICOL 13
#define COL_VL 3
#define COL_PN 4
#define COL_P4 5
#define COL_AK 6
#define COL_SU 7
#define COL_DU 8
#define COL_CM 9
#define COL_FL 12
#define INS_N 15
#define KNOB_N 4
#define KIT_ROOT 16
#define KIT_LOOP0 17
#define KIT_LOOP1 18
#define KIT_FADE 19
#define KIT_SHAPE 20
#define KIT_CHO 21
#define KIT_DELAY 22
#define KIT_DEPTH 23
#define KIT_SPEED 24
#define KIT_MIX 25
#define KIT_FB 26
#define KIT_WIDTH 27
#define KIT_DLY 28
#define KIT_DLY_MS 29
#define KIT_DLY_FB 30
#define KIT_DLY_MIX 31
#define KIT_LFO0 32
#define KIT_ENV0 (KIT_LFO0 + MIA_KIT_LFOS)
#define KIT_ROWS (KIT_ENV0 + MIA_KIT_ENVS)
/* The boxes start here, after a full kit LFO line. "pitch" used to be cut to "pitc". */
#define KIT_LIST_W 48

static const int kW[ICOL] = {6, 6, 6, 4, 4, 4, 5, 5, 5, 5, 5, 5, 8};
static const int kAt[ICOL] = {0, 8, 16, 24, 30, 36, 42, 49, 56, 63, 70, 77, 84};
static const char kHead[] =
    "NT      N2      N3      VL    PN    P4    AK     SU     DU     C1     C2     C3     FL      ";

typedef struct Ent {
    char name[256];
    int dir;
} Ent;

typedef struct Picker {
    int on;
    int mode;
    char dir[PATH_MAX];
    char text[256];
    int focusName;
    int editing;            /* 1 while the save name takes letters */
    int caret;
    Ent ents[PICK_MAX];
    int count;
    int sel;
    int top;
} Picker;

struct App {
    pthread_mutex_t mu;
    MiaSong song;
    MiaEngine engine;
    short *noise;
    JamClock clock;
    int jamOn;
    int extClock;
    int sync;
    unsigned int tempo;
    unsigned int meter;
    int running;
    long nudgeUs;
    unsigned long mb;
    int soundErr;
    int page;
    int ch;
    int row;
    int col;
    int lfo;
    int lfoTop;
    int knob;
    int top;
    int visible;
    int helpTop;
    int digits;
    int digitN;
    int haveCell;
    int copyNum;
    int haveLine;
    MiaStep lineCopy;
    int visual;
    int visRow;
    int haveBlock;
    int blockN;
    MiaStep block[MIA_MAX_ROWS];
    int scene;
    int kit;
    int kitRow;
    int kitCol;
    int wtOn;
    int wtRow;
    int wtSel;
    int wtTop;
    int wtField;
    char wtFind[24];
    int wavScene;              /* 0..15, the scene a wav export writes */
    int wavLoops;              /* how many times the longest pattern plays */
    int wavTail;               /* seconds of release after the patterns stop */
    char wavDir[PATH_MAX];     /* folder the export writes into */
    char wavName[48];
    int wavCaret;              /* character under the cursor while a wav field is open */
    char projDir[PATH_MAX];    /* folder of the last opened or saved project */
    char projName[256];
    char sampleDir[PATH_MAX];  /* folder the sample browser returns to */
    int wavPct;                /* 0..100 while a wav is writing, else -1 */
    void (*paint)(void *);
    void *paintArg;
    int haveLfo;
    MiaLfo lfoCopy;
    int env;
    int envTop;
    int haveEnv;
    MiaEnv envCopy;
    char hintText[96];
    unsigned long long hintUntil;
    int quit;
    int askNew;                 /* ctrl-n is waiting for y */
    int playKeys;
    int field;                  /* entering a value on the sequencer cell */
    int followPlay;             /* 1 scrolls the pattern with the playhead. 0 leaves the pattern where the cursor is */
    int zone;                   /* sample slot on the instrument map, 0..15 */
    int backPage;               /* page under settings */
    int helpBack;               /* page under help */
    int wavBack;                /* page under wav export */
    int keyOct;                 /* octave of the keyboard, shown in the side panel */
    short *hearPcm;
    unsigned long hearFrames;
    Picker pick;
    void *undoHist[100];
    int undoN;
    void *redoHist[100];
    int redoN;
};

static double gUsFactor = 0;

static unsigned long long app_now(void)
{
    return (unsigned long long)((double)mach_absolute_time() * gUsFactor);
}

static void time_init(void)
{
    mach_timebase_info_data_t tb;

    mach_timebase_info(&tb);
    gUsFactor = (double)tb.numer / (double)tb.denom / 1000.0;
}

static int on_seq(const App *a)
{
    return a->page >= 0 && a->page < MIA_CHANNELS;
}

static int on_lfo(const App *a)
{
    return a->page == PAGE_LFO;
}

static int on_env(const App *a)
{
    return a->page == PAGE_ENV;
}

static int on_mix(const App *a)
{
    return a->page == PAGE_MIX;
}

static int on_jam(const App *a)
{
    return a->page == PAGE_JAM;
}

static int on_help(const App *a)
{
    return a->page == PAGE_HELP;
}

static int on_set(const App *a)
{
    return a->page == PAGE_SET;
}

static int on_ins(const App *a)
{
    return a->page == PAGE_INS;
}

static int on_scene(const App *a)
{
    return a->page == PAGE_SCENE;
}

static int on_kit(const App *a)
{
    return a->page == PAGE_KIT;
}

static int on_chain(const App *a)
{
    return a->page == PAGE_CHAIN;
}

static int on_wav(const App *a)
{
    return a->page == PAGE_WAV;
}

static int is_note_col(int col)
{
    return col >= 0 && col < 3;
}

static unsigned char *note_ptr(MiaStep *s, int col)
{
    if (s == NULL)
        return NULL;
    if (col <= 0)
        return &s->note;
    if (col >= 3)
        return &s->note;
    return &s->chord[col - 1];
}

static MiaPattern *edit_of(App *a)
{
    MiaChannel *ch;
    int p;

    if (a->ch < 0)
        a->ch = 0;
    if (a->ch >= MIA_CHANNELS)
        a->ch = MIA_CHANNELS - 1;
    ch = &a->song.ch[a->ch];
    p = (int)ch->editPat;
    if (p < 0 || p >= MIA_PATTERNS)
        p = 0;
    return &ch->pat[p];
}

static MiaPattern *edit_of_ch(App *a, int idx)
{
    MiaChannel *ch;
    int p;

    if (idx < 0)
        idx = 0;
    if (idx >= MIA_CHANNELS)
        idx = MIA_CHANNELS - 1;
    ch = &a->song.ch[idx];
    p = (int)ch->editPat;
    if (p < 0 || p >= MIA_PATTERNS)
        p = 0;
    return &ch->pat[p];
}

static int cm_slot(int col)
{
    if (col >= COL_CM && col < COL_CM + MIA_CMDS)
        return col - COL_CM;
    return -1;
}

static void hint(App *a, const char *s)
{
    snprintf(a->hintText, sizeof a->hintText, "%s", s);
    a->hintUntil = app_now() + 3500000ULL;
}

static int col_max(const App *a)
{
    if (on_lfo(a)) {
        int i;
        int tr;

        i = a->lfo;
        if (i < 0)
            i = 0;
        if (i >= MIA_LFOS)
            i = MIA_LFOS - 1;
        tr = a->song.lfo[i].track;
        if (tr >= MIA_CHANNELS && tr < MIA_CHANNELS + MIA_LFOS)
            return 7;
        return 5;
    }
    if (on_env(a))
        return 4;
    if (on_ins(a))
        return INS_N - 1;
    if (on_kit(a))
        return 6;
    if (on_chain(a))
        return 1;
    if (on_wav(a))
        return 0;
    if (on_scene(a))
        return MIA_CHANNELS - 1;
    if (on_seq(a))
        return ICOL - 1;
    return 0;
}

static MiaLfo *cur_lfo(App *a)
{
    if (a->lfo < 0)
        a->lfo = 0;
    if (a->lfo >= MIA_LFOS)
        a->lfo = MIA_LFOS - 1;
    return &a->song.lfo[a->lfo];
}

static int track_is_lfo(int track)
{
    return track >= MIA_CHANNELS && track < MIA_CHANNELS + MIA_LFOS;
}

static int track_limit(void)
{
    return MIA_CHANNELS + MIA_LFOS;
}

static int step_track(int track, int self, int dir)
{
    int v;
    int guard;

    v = track;
    for (guard = 0; guard < track_limit(); guard++) {
        v += dir;
        if (v < 0)
            v = track_limit() - 1;
        if (v >= track_limit())
            v = 0;
        if (!(track_is_lfo(v) && v - MIA_CHANNELS == self))
            return v;
    }
    return 0;
}

static void clamp_lfo(MiaLfo *lfo)
{
    if (lfo->shape > MIA_LFO_ISAW)
        lfo->shape = MIA_LFO_SINE;
    if (lfo->mode > MIA_LFO_BAR)
        lfo->mode = MIA_LFO_MS;
    if (lfo->track >= track_limit())
        lfo->track = 0;
    if (track_is_lfo(lfo->track)) {
        if (lfo->dest > 2)
            lfo->dest = 0;
    } else if (lfo->dest >= MIA_DEST_COUNT) {
        lfo->dest = MIA_DEST_PITCH;
    }
    if (lfo->ms < 10)
        lfo->ms = 10;
    if (lfo->ms > MIA_LFO_MAX_MS)
        lfo->ms = MIA_LFO_MAX_MS;
    if (lfo->barsQ < 1)
        lfo->barsQ = 1;
    if (lfo->barsQ > 1024)
        lfo->barsQ = 1024;
}

static int env_dest_ok(int dest)
{
    return dest == MIA_DEST_PITCH || dest == MIA_DEST_VOL || dest == MIA_DEST_PAN
        || dest == MIA_DEST_P4 || dest == MIA_DEST_CUT
        || dest == MIA_DEST_LFO || dest == MIA_DEST_LFO_RATE;
}

static int env_aims_lfo(int dest)
{
    return dest == MIA_DEST_LFO || dest == MIA_DEST_LFO_RATE;
}

static void clamp_env(MiaEnv *env)
{
    if (env->track >= MIA_CHANNELS)
        env->track = 0;
    if (!env_dest_ok(env->dest))
        env->dest = MIA_DEST_VOL;
    if (env->atkMs > 4000)
        env->atkMs = 4000;
    if (env->decMs > 4000)
        env->decMs = 4000;
    if (env->relMs > 30000)
        env->relMs = 30000;
}

static void clamp_cursor(App *a)
{
    int n;
    int i;
    int maxCol;

    if (on_seq(a))
        a->ch = a->page;
    if (a->ch < 0)
        a->ch = 0;
    if (a->ch >= MIA_CHANNELS)
        a->ch = MIA_CHANNELS - 1;
    n = edit_of(a)->length;
    if (n < 1)
        n = 1;
    if (n > MIA_MAX_ROWS)
        n = MIA_MAX_ROWS;
    edit_of(a)->length = (unsigned short)n;
    if (a->lfo < 0)
        a->lfo = 0;
    if (a->lfo >= MIA_LFOS)
        a->lfo = MIA_LFOS - 1;
    for (i = 0; i < MIA_LFOS; i++) {
        clamp_lfo(&a->song.lfo[i]);
        if (a->song.lfo[i].track == (unsigned char)(MIA_CHANNELS + i))
            a->song.lfo[i].track = 0;
    }
    if (a->env < 0)
        a->env = 0;
    if (a->env >= MIA_ENVS)
        a->env = MIA_ENVS - 1;
    for (i = 0; i < MIA_ENVS; i++)
        clamp_env(&a->song.env[i]);
    if (on_mix(a)) {
        if (a->row < 0)
            a->row = 0;
        if (a->row >= MIA_CHANNELS)
            a->row = MIA_CHANNELS - 1;
        if (a->col < 0)
            a->col = 0;
        if (a->col > 1)
            a->col = 1;
        return;
    }
    if (on_jam(a)) {
        if (a->col < 0)
            a->col = 0;
        if (a->col > 2)
            a->col = 2;
        return;
    }
    if (on_ins(a)) {
        if (a->col < 0)
            a->col = 0;
        if (a->col >= INS_N)
            a->col = INS_N - 1;
        return;
    }
    if (on_kit(a)) {
        if (a->kit < 0)
            a->kit = 0;
        if (a->kit >= MIA_KITS)
            a->kit = MIA_KITS - 1;
        if (a->kitRow < -1)
            a->kitRow = -1;
        if (a->kitRow >= KIT_ROWS)
            a->kitRow = KIT_ROWS - 1;
        if (a->kitCol < 0)
            a->kitCol = 0;
        if (a->kitCol > 6)
            a->kitCol = 6;
        return;
    }
    if (on_chain(a)) {
        if (a->row < 0)
            a->row = 0;
        if (a->row >= MIA_CHAIN)
            a->row = MIA_CHAIN - 1;
        if (a->col < 0)
            a->col = 0;
        if (a->col > 1)
            a->col = 1;
        return;
    }
    if (on_scene(a)) {
        if (a->row < 0)
            a->row = 0;
        if (a->row >= MIA_SCENES)
            a->row = MIA_SCENES - 1;
        if (a->col < 0)
            a->col = 0;
        if (a->col > MIA_CHANNELS)
            a->col = MIA_CHANNELS;
        return;
    }
    if (on_wav(a)) {
        if (a->row < 0)
            a->row = 0;
        if (a->row > 4)
            a->row = 4;
        a->col = 0;
        return;
    }
    if (on_help(a))
        return;
    if (a->row >= n)
        a->row = n - 1;
    if (a->row < 0)
        a->row = 0;
    maxCol = col_max(a);
    if (a->col < 0)
        a->col = 0;
    if (a->col > maxCol)
        a->col = maxCol;
}

/* The grid follows the playhead while that mode is on, and also whenever
   the cursor has left the pattern for the side column. */
static int view_follows(const App *a)
{
    if (!a->running || !on_seq(a) || a->field)
        return 0;
    if (a->knob >= 0)
        return 1;
    return a->followPlay;
}

static void reveal(App *a)
{
    if (view_follows(a))
        return;
    if (a->visible < 1)
        a->visible = 1;
    if (a->row < a->top)
        a->top = a->row;
    if (a->row >= a->top + a->visible)
        a->top = a->row - a->visible + 1;
    if (a->top < 0)
        a->top = 0;
}

static unsigned char *field_ptr(App *a)
{
    MiaStep *s;

    if (!on_seq(a) || cm_slot(a->col) >= 0 || a->col == COL_FL)
        return NULL;
    if (a->row < 0 || a->row >= edit_of(a)->length || a->row >= MIA_MAX_ROWS)
        return NULL;
    s = &edit_of(a)->step[a->row];
    if (a->col == COL_VL)
        return &s->amp;
    if (a->col == COL_PN)
        return &s->pan;
    if (a->col == COL_P4)
        return &s->p4;
    if (a->col == COL_AK)
        return &s->atk;
    if (is_note_col(a->col))
        return note_ptr(s, a->col);
    return NULL;
}

static unsigned short *gate_ptr(App *a)
{
    MiaStep *s;

    if (!on_seq(a) || (a->col != COL_SU && a->col != COL_DU))
        return NULL;
    if (a->row < 0 || a->row >= edit_of(a)->length)
        return NULL;
    s = &edit_of(a)->step[a->row];
    if (a->col == COL_SU)
        return &s->sus;
    return &s->dur;
}

static int gate_max(const App *a)
{
    if (a->col == COL_SU)
        return MIA_SUS_MAX_MS;
    return MIA_DUR_MAX_MS;
}

static void set_gate_ms(App *a, int ms)
{
    unsigned short *p;
    int max;

    p = gate_ptr(a);
    if (p == NULL)
        return;
    max = gate_max(a);
    if (ms <= 0) {
        *p = 0;
        return;
    }
    if (ms > max)
        ms = max;
    *p = (unsigned short)ms;
}

static void commit_digits(App *a);
static int side_page(const App *a);
static void launch_scene_at(App *a, int s, int when);
static void goto_page(App *a, int page);
static void store_scene_mix(App *a);
static void load_scene_mix(App *a);
static int wav_cursor_on(const App *a);
static void release_samples(MiaSong *s);
static void audition_zone(App *a);
static void nudge_zone_edge(App *a, int hiEdge, int dir);
static void note_text(char *dst, int dstLen, unsigned char note);
static int place_cmd(App *a, int kind, int arg, int keep);
static void put_str(Screen *s, int x, int y, const char *str, int hx, int hw);
static int piano_pc(int ch);
static MiaChannel *kit_channel(App *a);

static void move_col(App *a, int d)
{
    int maxCol;

    commit_digits(a);
    if (on_kit(a)) {
        a->kitCol += d;
        clamp_cursor(a);
        return;
    }
    maxCol = col_max(a);
    a->col += d;
    if (a->col > maxCol)
        a->col = maxCol;
    if (a->col < 0)
        a->col = 0;
    if (on_seq(a))
        a->ch = a->page;
    clamp_cursor(a);
}

/* Side panel, top to bottom: octave, sound, vol, BPM, slide, scene, jam, meter, nudge. */
static const int kSide[9] = {9, 8, 0, 1, 2, 3, 7, 5, 6};

static int kit_fx(int row)
{
    return row >= KIT_CHO && row <= KIT_DLY_MIX;
}

/* Wav loop points and the table shape live in their own box, not the main list. */
static int kit_machine(int row)
{
    return row == KIT_ROOT || row == KIT_LOOP0 || row == KIT_LOOP1
        || row == KIT_FADE || row == KIT_SHAPE;
}

static int app_scene(const App *a)
{
    int s;

    if (a == 0)
        return 0;
    s = a->scene;
    if (s < 0 || s >= MIA_SCENES)
        return 0;
    return s;
}

/* The instrument the open scene plays on this kit slot. */
static MiaKit *scene_kit(const App *a, int slot)
{
    MiaSong *song;

    song = (MiaSong *)&a->song;
    if (slot < 0 || slot >= MIA_KITS)
        slot = 0;
    return &song->kit[app_scene(a)][slot];
}

static int kit_inst(const App *a)
{
    if (a->kit < 0 || a->kit >= MIA_KITS)
        return MIA_SINE;
    return (int)scene_kit(a, a->kit)->instrument;
}

static int machine_len(int inst)
{
    if (inst == MIA_WAV)
        return 4;
    if (inst == MIA_TABLE)
        return 1;
    return 0;
}

static int machine_from_index(int inst, int index)
{
    static const int wav[4] = {KIT_ROOT, KIT_LOOP0, KIT_LOOP1, KIT_FADE};

    if (inst == MIA_WAV) {
        if (index < 0 || index > 3)
            return -1;
        return wav[index];
    }
    if (inst == MIA_TABLE && index == 0)
        return KIT_SHAPE;
    return -1;
}

static int machine_index(int inst, int row)
{
    int i;
    int n;

    n = machine_len(inst);
    for (i = 0; i < n; i++) {
        if (machine_from_index(inst, i) == row)
            return i;
    }
    return -1;
}

/* Lines in the machine box, including its borders. A wav box also names the sample. */
static int machine_box_lines(int inst)
{
    if (inst == MIA_WAV)
        return 7;
    if (inst == MIA_TABLE)
        return 3;
    return 0;
}

/* The machine box is beside the list. A wav box spends one line on the sample name. */
static int machine_slot(int inst, int row)
{
    int i;

    i = machine_index(inst, row);
    if (i < 0)
        return -1;
    if (inst == MIA_WAV)
        return 2 + i;
    return 1 + i;
}

static int row_at_machine_slot(int inst, int slot)
{
    int base;
    int i;

    base = (inst == MIA_WAV) ? 2 : 1;
    i = slot - base;
    if (i < 0 || i >= machine_len(inst))
        return -1;
    return machine_from_index(inst, i);
}

/* Content line of a left-list row. Effects and machine rows are drawn beside it.
   A blank line sits in front of the first LFO and the first envelope. */
static int kit_left_slot(int row)
{
    int r;
    int y;

    if (row < 0 || kit_fx(row) || kit_machine(row))
        return -1;
    y = 0;
    for (r = 0; r < row; r++) {
        if (kit_fx(r) || kit_machine(r))
            continue;
        if (r == KIT_LFO0 || r == KIT_ENV0)
            y++;
        y++;
    }
    return y;
}

/* Chorus is stacked on delay, to the right of the machine box, from the same top line.
   A blank line sits between the two boxes. */
static int kit_fx_slot(int inst, int row)
{
    (void)inst;
    if (row >= KIT_CHO && row <= KIT_WIDTH)
        return 1 + (row - KIT_CHO);
    if (row >= KIT_DLY && row <= KIT_DLY_MIX)
        return 11 + (row - KIT_DLY);
    return -1;
}

static int kit_fx_at_slot(int inst, int slot)
{
    (void)inst;
    if (slot >= 1 && slot <= 7)
        return KIT_CHO + (slot - 1);
    if (slot >= 11 && slot <= 14)
        return KIT_DLY + (slot - 11);
    return -1;
}

static int kit_left_at_slot(int slot)
{
    int r;
    int y;

    if (slot < 0)
        return -1;
    y = 0;
    for (r = 0; r < KIT_ROWS; r++) {
        if (kit_fx(r) || kit_machine(r))
            continue;
        if (r == KIT_LFO0 || r == KIT_ENV0) {
            if (y == slot)
                return -1;
            y++;
        }
        if (y == slot)
            return r;
        y++;
    }
    return -1;
}

/* Status fields start two lines below the kit list and one line below the first pattern row. */
static int status_for_slot(int slot)
{
    int vis;

    vis = slot - 2;
    if (vis < 0 || vis > 8)
        return -1;
    return kSide[vis];
}

static int at_right_edge(const App *a)
{
    int slot;
    int fx;

    if (a->field || !side_page(a) || a->knob >= 0)
        return 0;
    if (on_kit(a)) {
        int mach;

        if (kit_machine(a->kitRow)) {
            int mslot;

            mslot = machine_slot(kit_inst(a), a->kitRow);
            if (kit_fx_at_slot(kit_inst(a), mslot) >= 0)
                return 0;
            return status_for_slot(mslot) >= 0;
        }
        if (kit_fx(a->kitRow))
            return status_for_slot(kit_fx_slot(kit_inst(a), a->kitRow)) >= 0;
        slot = kit_left_slot(a->kitRow);
        fx = kit_fx_at_slot(kit_inst(a), slot);
        if (fx >= 0 && a->kitCol <= 0)
            return 0;
        mach = row_at_machine_slot(kit_inst(a), slot);
        if (mach >= 0 && (a->kitRow < KIT_LFO0 || a->kitCol >= 6))
            return 0;
        if (a->kitRow >= KIT_LFO0 && a->kitCol < 6)
            return 0;
        return status_for_slot(slot) >= 0;
    }
    if (on_seq(a) || on_scene(a) || on_chain(a))
        return a->col >= col_max(a);
    return 0;
}

static void enter_side(App *a)
{
    int vis;

    commit_digits(a);
    if (on_seq(a))
        vis = a->row - a->top - 1;
    else if (on_kit(a)) {
        int slot;

        if (kit_fx(a->kitRow))
            slot = kit_fx_slot(kit_inst(a), a->kitRow);
        else if (kit_machine(a->kitRow))
            slot = machine_slot(kit_inst(a), a->kitRow);
        else
            slot = kit_left_slot(a->kitRow);
        vis = slot - 2;
    } else
        vis = a->row;
    if (vis < 0)
        vis = 0;
    if (vis > 8)
        vis = 8;
    a->knob = kSide[vis];
}

static void move_row(App *a, int d)
{
    commit_digits(a);
    if (on_kit(a)) {
        int n;
        int step;
        int inst;

        inst = kit_inst(a);
        step = d < 0 ? -1 : 1;
        if (kit_machine(a->kitRow)) {
            int i;
            int nxt;

            i = machine_index(inst, a->kitRow);
            if (i < 0) {
                a->kitRow = 0;
                return;
            }
            i += d;
            if (i < 0)
                return;
            if (i >= machine_len(inst))
                return;
            nxt = machine_from_index(inst, i);
            if (nxt >= 0)
                a->kitRow = nxt;
            return;
        }
        if (kit_fx(a->kitRow)) {
            int i;

            if (a->kitRow <= KIT_WIDTH)
                i = a->kitRow - KIT_CHO;
            else
                i = 7 + (a->kitRow - KIT_DLY);
            i += d;
            if (i < 0)
                return;
            if (i > 10)
                i = 10;
            if (i <= 6)
                a->kitRow = KIT_CHO + i;
            else
                a->kitRow = KIT_DLY + (i - 7);
            return;
        }
        n = a->kitRow + d;
        while (kit_fx(n) || kit_machine(n))
            n += step;
        a->kitRow = n;
        clamp_cursor(a);
        return;
    }
    a->row += d;
    clamp_cursor(a);
    reveal(a);
}

static int unit_of(int byte)
{
    if (byte <= 0)
        return 0;
    if (byte >= 255)
        return 100;
    return (byte * 100 + 127) / 255;
}

static int byte_of_unit(int hundredths)
{
    if (hundredths <= 0)
        return 0;
    if (hundredths >= 100)
        return 255;
    return (hundredths * 255 + 50) / 100;
}

static void unit_text(char *dst, int dstLen, int hundredths)
{
    if (hundredths < 0)
        hundredths = 0;
    if (hundredths > 100)
        hundredths = 100;
    snprintf(dst, (size_t)dstLen, "%d.%02d", hundredths / 100, hundredths % 100);
}

static int heard_scene(const App *a)
{
    int s;

    s = a->scene;
    if (a->engine.mixWait)
        s = a->engine.mixScene;
    if (s < 0 || s >= MIA_SCENES)
        s = 0;
    return s;
}

static unsigned int clamp_bpm(unsigned int t)
{
    if (t < JAM_TEMPO_MIN)
        t = JAM_TEMPO_MIN;
    if (t > JAM_TEMPO_MAX)
        t = JAM_TEMPO_MAX;
    return t;
}

/* Store a BPM on one scene. The clock follows when that scene is the one playing. */
static void set_scene_bpm(App *a, int scene, unsigned int t)
{
    t = clamp_bpm(t);
    if (scene < 0 || scene >= MIA_SCENES)
        scene = 0;
    a->song.sceneTempo[scene] = (unsigned short)t;
    if (a->jamOn && a->extClock)
        return;
    if (scene != heard_scene(a))
        return;
    jam_set_tempo(&a->clock, t, app_now());
    a->song.tempo = (unsigned short)a->clock.tempo_x100;
}

static void remember_bpm(App *a, unsigned int t)
{
    set_scene_bpm(a, heard_scene(a), t);
}

static void apply_scene_bpm(App *a)
{
    int s;
    unsigned int t;

    if (a->jamOn && a->extClock)
        return;
    s = a->scene;
    if (s < 0 || s >= MIA_SCENES)
        s = 0;
    t = clamp_bpm(a->song.sceneTempo[s]);
    a->song.sceneTempo[s] = (unsigned short)t;
    jam_set_tempo(&a->clock, t, app_now());
    a->song.tempo = (unsigned short)a->clock.tempo_x100;
}

static void apply_knob_digits(App *a)
{
    int v;

    v = a->digits;
    if (v < 0)
        return;
    if (a->knob == 0) {
        if (v > 100)
            v = 100;
        a->song.master = (unsigned char)byte_of_unit(v);
    } else if (a->knob == 1) {
        if (!(a->jamOn && a->extClock)) {
            if (v < 20)
                v = 20;
            if (v > 400)
                v = 400;
            remember_bpm(a, (unsigned int)v * 100U);
        }
    } else if (a->knob == 2) {
        if (v > 2000)
            v = 2000;
        a->song.slideMs = (unsigned short)v;
    } else if (a->knob == 3) {
        if (v < 1)
            v = 1;
        if (v > MIA_SCENES)
            v = MIA_SCENES;
        launch_scene_at(a, v - 1, 0);
    } else if (a->knob == 5) {
        if (v < 2)
            v = 2;
        if (v > 8)
            v = 8;
        if (!(a->jamOn && a->extClock))
            jam_set_meter(&a->clock, (unsigned int)v);
    }
}

/* Channel pan is stored 0..255, 128 in the middle. The screen shows -255..255. */
static int pan_signed(int stored)
{
    if (stored < 0)
        stored = 0;
    if (stored > 255)
        stored = 255;
    if (stored <= 128)
        return (stored - 128) * 255 / 128;
    return (stored - 128) * 255 / 127;
}

static int pan_stored(int shown)
{
    if (shown < -255)
        shown = -255;
    if (shown > 255)
        shown = 255;
    if (shown <= 0)
        return 128 + shown * 128 / 255;
    return 128 + shown * 127 / 255;
}

static void mix_pan_text(char *dst, int n, int stored)
{
    int v;

    v = pan_signed(stored);
    if (v <= -255)
        snprintf(dst, (size_t)n, "L");
    else if (v >= 255)
        snprintf(dst, (size_t)n, "R");
    else if (v == 0)
        snprintf(dst, (size_t)n, "0");
    else
        snprintf(dst, (size_t)n, "%+d", v);
}

static void mix_pan_typing(char *dst, int n, int digits, int stored)
{
    int show;

    show = digits;
    if (pan_signed(stored) < 0)
        show = -show;
    if (show <= -255)
        snprintf(dst, (size_t)n, "L");
    else if (show >= 255)
        snprintf(dst, (size_t)n, "R");
    else if (show == 0)
        snprintf(dst, (size_t)n, "0");
    else
        snprintf(dst, (size_t)n, "%+d", show);
}

static void set_mix_pan(unsigned char *p, int shown)
{
    int b;

    b = pan_stored(shown);
    if (b < 0)
        b = 0;
    if (b > 255)
        b = 255;
    *p = (unsigned char)b;
}

static void nudge_mix_pan(unsigned char *p, int delta)
{
    int b;

    b = (int)(*p) + delta;
    if (b < 0)
        b = 0;
    if (b > 255)
        b = 255;
    *p = (unsigned char)b;
}

static void apply_kit_digits(App *a)
{
    MiaKit *kit;
    MiaChannel *ch;
    int v;
    int row;

    if (a->kit < 0 || a->kit >= MIA_KITS)
        a->kit = 0;
    kit = scene_kit(a, a->kit);
    kit->used = 1;
    ch = kit_channel(a);
    v = a->digits;
    row = a->kitRow;
    if (row < 0) {
        if (v < 1)
            v = 1;
        if (v > MIA_KITS)
            v = MIA_KITS;
        a->kit = v - 1;
        return;
    }
    if (row == 1) {
        if (v > 100)
            v = 100;
        ch->mixVol = (unsigned char)byte_of_unit(v);
    } else if (row == 2) {
        if (kit->tune < 0)
            v = -v;
        if (v < -48)
            v = -48;
        if (v > 48)
            v = 48;
        kit->tune = (signed char)v;
    } else if (row == 3) {
        int shown;

        shown = v;
        if (pan_signed((int)ch->mixPan) < 0)
            shown = -shown;
        set_mix_pan(&ch->mixPan, shown);
    } else if (row == 5) {
        if (v < 0)
            v = 0;
        if (v > 22050)
            v = 22050;
        kit->cut = (unsigned short)v;
        ch->instCut = kit->cut;
        if (kit->filt == 0)
            kit->filt = 1;
        ch->instFilt = kit->filt;
    } else if (row == 6) {
        if (v > 8)
            v = 8;
        ch->muteGroup = (unsigned char)v;
    } else if (row == 7) {
        int g;

        g = (int)ch->muteGroup;
        if (g >= 1 && g <= 8) {
            if (v < 1)
                v = 1;
            if (v > MIA_POLY)
                v = MIA_POLY;
            a->song.groupPoly[g - 1] = (unsigned char)v;
        }
    } else if (row == 9) {
        if (v > 8)
            v = 8;
        ch->scGroup = (unsigned char)v;
    } else if (row == 10) {
        if (v > 255)
            v = 255;
        ch->scDepth = (unsigned char)v;
    } else if (row == 11) {
        if (v < 1)
            v = 1;
        if (v > MIA_POLY)
            v = MIA_POLY;
        kit->voices = (unsigned char)v;
    } else if (row == 12) {
        if (v > 4000)
            v = 4000;
        kit->adsrA = (unsigned short)v;
    } else if (row == 13) {
        if (v > 4000)
            v = 4000;
        kit->adsrD = (unsigned short)v;
    } else if (row == 14) {
        if (v > 255)
            v = 255;
        kit->adsrS = (unsigned char)v;
    } else if (row == 15) {
        if (v > MIA_REL_MAX_MS)
            v = MIA_REL_MAX_MS;
        kit->adsrR = (unsigned short)v;
    } else if (row == KIT_ROOT) {
        if (v < 1)
            v = 1;
        if (v > 127)
            v = 127;
        kit->wavRoot = (unsigned char)v;
    } else if (row == KIT_LOOP0 || row == KIT_LOOP1) {
        if (v < 0)
            v = 0;
        if (v > 10000)
            v = 10000;
        if (row == KIT_LOOP0)
            kit->wavLoopLo = (unsigned short)v;
        else
            kit->wavLoopHi = (unsigned short)v;
    } else if (row == KIT_FADE) {
        if (v < 0)
            v = 0;
        if (v > 1000)
            v = 1000;
        kit->wavFade = (unsigned short)v;
    } else if (row == KIT_CHO)
        kit->choOn = v ? 1 : 0;
    else if (row == KIT_DLY)
        kit->dlyOn = v ? 1 : 0;
    else if (row == KIT_DLY_MS) {
        if (v < 2)
            v = 2;
        if (v > 1000)
            v = 1000;
        kit->dlyMs = (unsigned short)v;
    } else if (row == KIT_DLY_FB) {
        if (v < 0)
            v = 0;
        if (v > 255)
            v = 255;
        kit->dlyFb = (unsigned char)v;
    } else if (row == KIT_DLY_MIX) {
        if (v < 0)
            v = 0;
        if (v > 255)
            v = 255;
        kit->dlyMix = (unsigned char)v;
    } else if (row == KIT_SHAPE) {
        if (v < 0)
            v = 0;
        if (mia_wt_count() > 0 && v >= mia_wt_count())
            v = mia_wt_count() - 1;
        kit->wtIndex = (unsigned short)v;
    } else if (row >= KIT_DELAY && row <= KIT_WIDTH) {
        unsigned char *p;

        if (v < 0)
            v = 0;
        if (v > 255)
            v = 255;
        p = &kit->choDelay;
        if (row == KIT_DEPTH)
            p = &kit->choDepth;
        else if (row == KIT_SPEED)
            p = &kit->choSpeed;
        else if (row == KIT_MIX)
            p = &kit->choMix;
        else if (row == KIT_FB)
            p = &kit->choFb;
        else if (row == KIT_WIDTH)
            p = &kit->choWidth;
        *p = (unsigned char)v;
    } else if (row >= KIT_LFO0 && row < KIT_ENV0) {
        MiaLfo *lfo;

        lfo = &kit->lfo[row - KIT_LFO0];
        if (a->kitCol == 2) {
            if (lfo->mode == MIA_LFO_MS) {
                if (v < 10)
                    v = 10;
                if (v > 10000)
                    v = 10000;
                lfo->ms = (unsigned short)v;
            } else {
                if (v < 1)
                    v = 1;
                if (v > 16)
                    v = 16;
                lfo->barsQ = (unsigned short)(v * 64);
            }
        } else if (a->kitCol == 3) {
            if (v > 255)
                v = 255;
            lfo->depth = (unsigned char)v;
        }
    } else if (row >= KIT_ENV0 && row < KIT_ROWS) {
        MiaEnv *env;
        int ei;

        ei = row - KIT_ENV0;
        env = &kit->env[ei];
        if (a->kitCol == 1) {
            if (v > 255)
                v = 255;
            env->depth = (unsigned char)v;
        } else if (a->kitCol == 2) {
            if (v > 4000)
                v = 4000;
            env->atkMs = (unsigned short)v;
        } else if (a->kitCol == 3) {
            if (v > 4000)
                v = 4000;
            env->decMs = (unsigned short)v;
        } else if (a->kitCol == 4) {
            if (v > 255)
                v = 255;
            env->susLvl = (unsigned char)v;
        } else if (a->kitCol == 5) {
            if (v > 30000)
                v = 30000;
            env->relMs = (unsigned short)v;
        } else if (a->kitCol >= 6 && env_aims_lfo(env->dest)) {
            if (v < 1)
                v = 1;
            if (v > MIA_KIT_LFOS)
                v = MIA_KIT_LFOS;
            kit->envLfo[ei] = (unsigned char)(v - 1);
        }
    }
}

static void commit_digits(App *a)
{
    unsigned char *p;
    MiaLfo *lfo;
    int bars;

    if (a->digits < 0)
        return;
    if (a->knob >= 0) {
        apply_knob_digits(a);
        a->digits = -1;
        a->digitN = 0;
        return;
    }
    if (on_ins(a)) {
        MiaChannel *ch;
        int v;
        int g;

        ch = &a->song.ch[a->ch];
        v = a->digits;
        if (a->col == 1) {
            if (ch->tune < 0)
                v = -v;
            if (v < -48)
                v = -48;
            if (v > 48)
                v = 48;
            ch->tune = (signed char)v;
        } else if (a->col == 2) {
            int shown;

            shown = v;
            if (pan_signed((int)ch->mixPan) < 0)
                shown = -shown;
            set_mix_pan(&ch->mixPan, shown);
        } else if (a->col == 4) {
            if (v < 0)
                v = 0;
            if (v > 22050)
                v = 22050;
            ch->instCut = (unsigned short)v;
            if (ch->instFilt == 0)
                ch->instFilt = 1;
        } else if (a->col == 5) {
            if (v > MIA_GROUPS)
                v = MIA_GROUPS;
            ch->muteGroup = (unsigned char)v;
        } else if (a->col == 6) {
            g = (int)ch->muteGroup;
            if (g >= 1 && g <= MIA_GROUPS) {
                if (v < 1)
                    v = 1;
                if (v > MIA_CHANNELS)
                    v = MIA_CHANNELS;
                a->song.groupPoly[g - 1] = (unsigned char)v;
            }
        } else if (a->col == 8) {
            if (v > MIA_GROUPS)
                v = MIA_GROUPS;
            ch->scGroup = (unsigned char)v;
        } else if (a->col == 9) {
            if (v > 255)
                v = 255;
            ch->scDepth = (unsigned char)v;
        } else if (a->col == 10) {
            if (v < 1)
                v = 1;
            if (v > MIA_POLY)
                v = MIA_POLY;
            ch->voices = (unsigned char)v;
        } else if (a->col == 11) {
            if (v > 4000)
                v = 4000;
            ch->adsrA = (unsigned short)v;
        } else if (a->col == 12) {
            if (v > 4000)
                v = 4000;
            ch->adsrD = (unsigned short)v;
        } else if (a->col == 13) {
            if (v > 255)
                v = 255;
            ch->adsrS = (unsigned char)v;
        } else if (a->col == 14) {
            if (v > MIA_REL_MAX_MS)
                v = MIA_REL_MAX_MS;
            ch->adsrR = (unsigned short)v;
        }
        a->digits = -1;
        a->digitN = 0;
        return;
    }
    if (on_kit(a)) {
        apply_kit_digits(a);
        a->digits = -1;
        a->digitN = 0;
        return;
    }
    if (on_chain(a)) {
        MiaChainLine *line;
        int v;

        v = a->digits;
        if (a->row < 0 || a->row >= MIA_CHAIN) {
            a->digits = -1;
            a->digitN = 0;
            return;
        }
        line = &a->song.ch[a->ch].chain[a->row];
        if (a->col == 0) {
            if (v < 1)
                v = 1;
            if (v > MIA_PATTERNS)
                v = MIA_PATTERNS;
            line->pat = (unsigned char)(v - 1);
            if (line->times == 0)
                line->times = 1;
        } else {
            if (v > 64)
                v = 64;
            line->times = (unsigned char)v;
        }
        a->song.ch[a->ch].chainRow = 0;
        a->song.ch[a->ch].chainLeft = a->song.ch[a->ch].chain[0].times;
        a->digits = -1;
        a->digitN = 0;
        return;
    }
    if (on_scene(a)) {
        int v;

        v = a->digits;
        if (a->col >= MIA_CHANNELS) {
            if (v < 20)
                v = 20;
            if (v > 400)
                v = 400;
            if (a->row >= 0 && a->row < MIA_SCENES)
                set_scene_bpm(a, a->row, (unsigned int)v * 100U);
            a->digits = -1;
            a->digitN = 0;
            return;
        }
        if (v < 1)
            v = 1;
        if (v > MIA_PATTERNS)
            v = MIA_PATTERNS;
        if (a->row >= 0 && a->row < MIA_SCENES && a->col >= 0 && a->col < MIA_CHANNELS)
            a->song.scenePat[a->row][a->col] = (unsigned char)(v - 1);
        a->digits = -1;
        a->digitN = 0;
        return;
    }
    if (on_mix(a)) {
        int v;

        v = a->digits;
        if (v < 0)
            v = 0;
        if (v > 255)
            v = 255;
        if (a->row < 0)
            a->row = 0;
        if (a->row >= MIA_CHANNELS)
            a->row = MIA_CHANNELS - 1;
        if (a->col == 1) {
            int shown;

            shown = v;
            if (pan_signed((int)a->song.ch[a->row].mixPan) < 0)
                shown = -shown;
            set_mix_pan(&a->song.ch[a->row].mixPan, shown);
        } else
            a->song.ch[a->row].mixVol = (unsigned char)v;
        a->digits = -1;
        a->digitN = 0;
        return;
    }
    if (on_lfo(a)) {
        lfo = cur_lfo(a);
        if (a->col == 3) {
            if (lfo->mode == MIA_LFO_BAR) {
                bars = a->digits;
                if (bars < 1)
                    bars = 1;
                if (bars > 16)
                    bars = 16;
                lfo->barsQ = (unsigned short)(bars * 64);
            } else {
                if (a->digits < 10)
                    a->digits = 10;
                if (a->digits > MIA_LFO_MAX_MS)
                    a->digits = MIA_LFO_MAX_MS;
                lfo->ms = (unsigned short)a->digits;
            }
        } else if (a->col == 4) {
            if (a->digits > 255)
                a->digits = 255;
            lfo->depth = (unsigned char)a->digits;
        } else if (a->col == 6 && track_is_lfo(lfo->track)) {
            int n;
            int self;

            n = a->digits;
            if (n < 1)
                n = 1;
            if (n > MIA_LFOS)
                n = MIA_LFOS;
            self = a->lfo;
            if (self < 0)
                self = 0;
            if (n - 1 == self) {
                if (n < MIA_LFOS)
                    n++;
                else if (n > 1)
                    n--;
            }
            lfo->track = (unsigned char)(MIA_CHANNELS + n - 1);
        }
    } else if (on_env(a)) {
        MiaEnv *env;

        env = &a->song.env[a->env];
        if (a->col == 1) {
            if (a->digits > 4000)
                a->digits = 4000;
            env->atkMs = (unsigned short)a->digits;
        } else if (a->col == 2) {
            if (a->digits > 30000)
                a->digits = 30000;
            env->relMs = (unsigned short)a->digits;
        } else if (a->col == 3) {
            if (a->digits > 255)
                a->digits = 255;
            env->depth = (unsigned char)a->digits;
        }
    } else if (on_seq(a) && a->col == COL_FL) {
        MiaStep *st;
        int hz;

        hz = a->digits;
        if (hz < 0)
            hz = 0;
        if (hz > 22050)
            hz = 22050;
        if (a->row >= 0 && a->row < edit_of(a)->length) {
            st = &edit_of(a)->step[a->row];
            st->cut = (unsigned short)hz;
            if (st->filt == 0)
                st->filt = 1;
        }
    } else if (on_seq(a) && a->col == 0 && a->song.ch[a->ch].hzMode) {
        MiaStep *st;
        int hz;
        long q8;

        hz = a->digits;
        if (hz < 1)
            hz = 1;
        if (hz > 20000)
            hz = 20000;
        if (a->row >= 0 && a->row < edit_of(a)->length) {
            st = &edit_of(a)->step[a->row];
            if (st->note == MIA_NOTE_REST || st->note == MIA_NOTE_TIE) {
                st->note = 69;
                if (st->amp == 0)
                    st->amp = 128;
                if (st->pan == 0)
                    st->pan = 128;
                if (st->dur == 0)
                    st->dur = 200;
                if (st->sus == 0)
                    st->sus = 40;
            }
            q8 = mia_note_q8_from_hz(hz);
            st->note = (unsigned char)(q8 >> 8);
            if (st->note < 1)
                st->note = 1;
            if (st->note > 127)
                st->note = 127;
            st->hz = (unsigned short)hz;
        }
    } else if (on_seq(a) && cm_slot(a->col) >= 0) {
        MiaStep *st;
        int slot;
        int pct;
        int sign;
        int kind;

        slot = cm_slot(a->col);
        pct = a->digits;
        if (pct < 0)
            pct = 0;
        if (a->row >= 0 && a->row < edit_of(a)->length) {
            st = &edit_of(a)->step[a->row];
            kind = (int)st->cmd[slot];
            if (kind == MIA_CMD_SWING) {
                if (pct > 100)
                    pct = 100;
                sign = (int)st->cmdArg[slot] - 100;
                if (sign < 0)
                    st->cmdArg[slot] = (unsigned char)(100 - pct);
                else
                    st->cmdArg[slot] = (unsigned char)(100 + pct);
            } else if (kind == MIA_CMD_BPM) {
                if (pct < 20)
                    pct = 20;
                if (pct > 255)
                    pct = 255;
                st->cmdArg[slot] = (unsigned char)pct;
            } else if (kind == MIA_CMD_SLIDE) {
                st->cmdArg[slot] = 0;
            } else {
                if (pct > 100)
                    pct = 100;
                st->cmd[slot] = MIA_CMD_PROB;
                st->cmdArg[slot] = (unsigned char)pct;
            }
        }
    } else if (a->col == COL_SU || a->col == COL_DU) {
        set_gate_ms(a, a->digits);
    } else if (a->col == COL_VL || a->col == COL_PN || a->col == COL_P4 || a->col == COL_AK
            || is_note_col(a->col)) {
        p = field_ptr(a);
        if (p != NULL) {
            if (a->col == COL_AK)
                *p = mia_attack_byte(a->digits);
            else {
                if (a->digits > 255)
                    a->digits = 255;
                *p = (unsigned char)a->digits;
            }
        }
    }
    a->digits = -1;
    a->digitN = 0;
}

static void put_note(App *a, unsigned char n)
{
    MiaStep *s;
    unsigned char *p;
    int fresh;
    int col;

    if (a->row < 0 || a->row >= edit_of(a)->length)
        return;
    s = &edit_of(a)->step[a->row];
    col = a->col;
    if (!is_note_col(col))
        col = 0;
    p = note_ptr(s, col);
    fresh = (*p == MIA_NOTE_REST && n != MIA_NOTE_REST && n != MIA_NOTE_TIE);
    *p = n;
    if (col == 0)
        s->hz = 0;
    if (!fresh)
        return;
    if (s->amp == 0)
        s->amp = 128;
    if (s->pan == 0)
        s->pan = 128;
    if (s->dur == 0)
        s->dur = 200;
    if (s->sus == 0)
        s->sus = 40;
}

static int pitch_class_of(unsigned char note)
{
    if (note == 0 || note >= 128)
        return 0;
    return (int)(note % 12);
}

static int octave_of(unsigned char note)
{
    if (note == 0 || note >= 128)
        return 4;
    return (int)(note / 12) - 1;
}

static int highest_octave(int pc)
{
    int n;

    if (pc < 0)
        pc = 0;
    if (pc > 11)
        pc = 11;
    n = pc;
    if (n < 1)
        n += 12;
    while (n + 12 <= 127)
        n += 12;
    if (n < 1)
        n = 1;
    return n / 12 - 1;
}

static unsigned char make_note(int pc, int oct)
{
    int n;

    if (pc < 0)
        pc = 0;
    if (pc > 11)
        pc = 11;
    n = pc + (oct + 1) * 12;
    if (n < 1)
        n = 1;
    if (n > 127)
        n = 127;
    return (unsigned char)n;
}

static int letter_class(int ch)
{
    if (ch >= 'A' && ch <= 'Z')
        ch = ch - 'A' + 'a';
    if (ch == 'c')
        return 0;
    if (ch == 'd')
        return 2;
    if (ch == 'e')
        return 4;
    if (ch == 'f')
        return 5;
    if (ch == 'g')
        return 7;
    if (ch == 'a')
        return 9;
    if (ch == 'b')
        return 11;
    return -1;
}

static void type_letter(App *a, int ch)
{
    int pc;

    pc = piano_pc(ch);
    if (pc < 0)
        return;
    put_note(a, make_note(pc, a->keyOct));
}

static void bump_key_oct(App *a, int dir)
{
    char msg[32];

    a->keyOct += dir;
    if (a->keyOct < 0)
        a->keyOct = 0;
    if (a->keyOct > 8)
        a->keyOct = 8;
    snprintf(msg, sizeof msg, "Octave %d", a->keyOct);
    hint(a, msg);
}

static void set_octave(App *a, int oct)
{
    unsigned char *p;

    p = field_ptr(a);
    if (p == NULL)
        return;
    a->digits = -1;
    a->digitN = 0;
    put_note(a, make_note(pitch_class_of(*p), oct));
}

static void type_digit(App *a, int d)
{
    int n;
    int cap;

    if (a->digits < 0) {
        a->digits = d;
        a->digitN = 1;
        return;
    }
    n = a->digits * 10 + d;
    cap = MIA_LFO_MAX_MS;
    if (on_scene(a))
        cap = (a->col >= MIA_CHANNELS) ? 400 : MIA_PATTERNS;
    else if (on_ins(a) && a->col == 1)
        cap = 48;
    else if (on_ins(a) && (a->col == 5 || a->col == 6 || a->col == 8))
        cap = 8;
    else if (on_ins(a) && a->col == 4)
        cap = 22050;
    else if (on_ins(a) && (a->col == 11 || a->col == 12))
        cap = 4000;
    else if (on_ins(a) && a->col == 14)
        cap = MIA_REL_MAX_MS;
    else if (on_kit(a) && (a->col == 3 || a->col == 4))
        cap = 4000;
    else if (on_kit(a) && a->col == 6)
        cap = MIA_REL_MAX_MS;
    else if (on_ins(a))
        cap = 255;
    else if (on_lfo(a) && a->col == 6)
        cap = MIA_LFOS;
    if (on_env(a) && a->col == 3)
        cap = 255;
    else if (on_env(a) && a->col == 1)
        cap = 4000;
    else if (on_env(a) && a->col == 2)
        cap = 30000;
    if (on_mix(a))
        cap = 255;
    else if (on_seq(a) && a->col == 0 && a->song.ch[a->ch].hzMode
            && a->song.ch[a->ch].instrument != MIA_NOISE)
        cap = 20000;
    else if (on_seq(a) && a->col == COL_FL)
        cap = 22050;
    else if (on_seq(a) && (a->col == COL_SU || a->col == COL_DU))
        cap = (a->col == COL_SU) ? MIA_SUS_MAX_MS : MIA_DUR_MAX_MS;
    else if (on_seq(a) && cm_slot(a->col) >= 0) {
        int slot;

        slot = cm_slot(a->col);
        if (a->row >= 0 && a->row < edit_of(a)->length
                && edit_of(a)->step[a->row].cmd[slot] == MIA_CMD_BPM)
            cap = 255;
        else
            cap = 100;
    } else if (on_seq(a) && a->col == COL_AK)
        cap = 500;
    else if (on_seq(a) && (is_note_col(a->col) || a->col == COL_VL
            || a->col == COL_PN || a->col == COL_P4))
        cap = 255;
    if (a->knob >= 0) {
        if (a->knob == 0)
            cap = 100;
        else if (a->knob == 1)
            cap = 400;
        else if (a->knob == 2)
            cap = 2000;
        else if (a->knob == 3)
            cap = MIA_SCENES;
        else if (a->knob == 5)
            cap = 8;
        else
            cap = 255;
    } else if (on_kit(a)) {
        int row;

        row = a->kitRow;
        if (row < 0)
            cap = MIA_KITS;
        else if (row == 1)
            cap = 100;
        else if (row == 2)
            cap = 64;
        else if (row == 3)
            cap = 255;
        else if (row == 5)
            cap = 22050;
        else if (row == 6 || row == 7 || row == 9)
            cap = 8;
        else if (row == 12 || row == 13)
            cap = 4000;
        else if (row == 15)
            cap = MIA_REL_MAX_MS;
        else if (row == KIT_ROOT)
            cap = 127;
        else if (row == KIT_LOOP0 || row == KIT_LOOP1)
            cap = 10000;
        else if (row == KIT_FADE)
            cap = 1000;
        else if (row == KIT_CHO || row == KIT_DLY)
            cap = 1;
        else if (row == KIT_DLY_MS)
            cap = 1000;
        else if (row == KIT_SHAPE)
            cap = mia_wt_count() > 0 ? mia_wt_count() - 1 : 0;
        else if (row >= KIT_LFO0 && row < KIT_ENV0 && a->kitCol == 2)
            cap = 10000;
        else if (row >= KIT_ENV0 && (a->kitCol == 2 || a->kitCol == 3))
            cap = 4000;
        else if (row >= KIT_ENV0 && a->kitCol == 5)
            cap = 30000;
        else
            cap = 255;
    }
    if (n > cap || a->digitN >= 5) {
        a->digits = d;
        a->digitN = 1;
        return;
    }
    a->digits = n;
    a->digitN++;
    if (a->field)
        return;
    if (on_scene(a) && a->col >= MIA_CHANNELS && a->digitN >= 3) {
        commit_digits(a);
    } else if (on_scene(a) && a->col < MIA_CHANNELS && a->digitN >= 2) {
        commit_digits(a);
    } else if (on_ins(a) && (a->col == 5 || a->col == 6 || a->col == 8)) {
        commit_digits(a);
    } else if (on_ins(a) && a->col == 1 && a->digitN >= 2) {
        commit_digits(a);
    } else if (on_ins(a) && (a->col == 2 || a->col == 9) && a->digitN >= 3) {
        commit_digits(a);
    } else if (on_ins(a) && a->col == 4 && a->digitN >= 5) {
        commit_digits(a);
    } else if (on_mix(a) && a->digitN >= 3) {
        commit_digits(a);
    } else if (on_seq(a) && a->col == 0 && a->song.ch[a->ch].hzMode
            && a->song.ch[a->ch].instrument != MIA_NOISE && a->digitN >= 5) {
        commit_digits(a);
    } else if (on_seq(a) && a->col == COL_FL && a->digitN >= 5) {
        commit_digits(a);
    } else if (on_seq(a) && cm_slot(a->col) >= 0 && a->digitN >= 3) {
        commit_digits(a);
    } else if (on_env(a) && a->col == 3 && a->digitN >= 3) {
        commit_digits(a);
    } else if (on_env(a) && (a->col == 1 || a->col == 2) && a->digitN >= 4) {
        commit_digits(a);
    } else if (on_seq(a) && a->col >= 1 && a->col <= 3 && a->digitN >= 3) {
        commit_digits(a);
        move_col(a, 1);
    } else if (on_seq(a) && a->col >= 4 && a->col <= 6 && a->digitN >= 4) {
        commit_digits(a);
    } else if (on_lfo(a) && a->col == 4 && a->digitN >= 3) {
        commit_digits(a);
    } else if (on_lfo(a) && a->col == 6 && a->digitN >= 2) {
        commit_digits(a);
    } else if (on_lfo(a) && a->col == 3 && a->digitN >= 5) {
        commit_digits(a);
    }
}

static void nudge_gate(App *a, int delta)
{
    unsigned short *p;
    int ms;
    int max;

    p = gate_ptr(a);
    if (p == NULL)
        return;
    max = gate_max(a);
    if (*p == MIA_GATE_HOLD) {
        if (delta >= 0)
            return;
        ms = max + delta + 1;
        if (ms < 1)
            ms = 1;
        if (ms > max)
            ms = max;
        *p = (unsigned short)ms;
        return;
    }
    ms = (*p == 0) ? 0 : (int)(*p);
    ms += delta;
    if (ms <= 0) {
        *p = 0;
        return;
    }
    if (ms > max)
        ms = max;
    *p = (unsigned short)ms;
}

static void nudge_filter(App *a, int delta)
{
    MiaStep *st;
    int hz;

    if (a->row < 0 || a->row >= edit_of(a)->length)
        return;
    st = &edit_of(a)->step[a->row];
    if (st->filt == 0)
        st->filt = 1;
    hz = (int)st->cut;
    if (delta == 1 || delta == -1)
        hz += delta * 10;
    else if (delta > 0)
        hz = (hz < 1) ? 20 : hz * 2;
    else
        hz /= 2;
    if (hz < 0)
        hz = 0;
    if (hz > 22050)
        hz = 22050;
    st->cut = (unsigned short)hz;
}

static void nudge_cell(App *a, int delta)
{
    unsigned char *p;
    int v;

    commit_digits(a);
    if (on_lfo(a) || on_env(a))
        return;
    if (a->col == COL_FL) {
        nudge_filter(a, delta);
        return;
    }
    if (cm_slot(a->col) >= 0) {
        MiaStep *st;
        int slot;
        int kind;
        int arg;
        int pct;

        if (a->row < 0 || a->row >= edit_of(a)->length)
            return;
        st = &edit_of(a)->step[a->row];
        slot = cm_slot(a->col);
        kind = (int)st->cmd[slot];
        arg = (int)st->cmdArg[slot];
        if (kind == MIA_CMD_SLIDE)
            return;
        if (kind == MIA_CMD_SWING) {
            pct = arg - 100 + delta;
            if (pct < -100)
                pct = -100;
            if (pct > 100)
                pct = 100;
            st->cmdArg[slot] = (unsigned char)(pct + 100);
            return;
        }
        if (kind == MIA_CMD_BPM) {
            if (arg < 20)
                arg = 120;
            arg += delta;
            if (arg < 20)
                arg = 20;
            if (arg > 255)
                arg = 255;
            st->cmdArg[slot] = (unsigned char)arg;
            return;
        }
        if (kind != MIA_CMD_PROB) {
            st->cmd[slot] = MIA_CMD_PROB;
            st->cmdArg[slot] = 100;
            return;
        }
        pct = arg + delta;
        if (pct < 0)
            pct = 0;
        if (pct > 100)
            pct = 100;
        st->cmdArg[slot] = (unsigned char)pct;
        return;
    }
    if (a->col == COL_SU || a->col == COL_DU) {
        nudge_gate(a, delta);
        return;
    }
    p = field_ptr(a);
    if (p == NULL)
        return;
    if (a->col == 0 && a->song.ch[a->ch].hzMode
            && a->song.ch[a->ch].instrument != MIA_NOISE) {
        MiaStep *st;
        int hz;
        int wasRest;
        long q8;

        if (a->row < 0 || a->row >= edit_of(a)->length)
            return;
        st = &edit_of(a)->step[a->row];
        if (st->note == MIA_NOTE_TIE)
            return;
        wasRest = (st->note == MIA_NOTE_REST);
        if (wasRest && delta < 0)
            return;
        if (st->hz > 0)
            hz = (int)st->hz;
        else
            hz = mia_hz_from_note(st->note);
        if (hz < 1)
            hz = 440;
        hz += delta;
        if (hz < 1)
            hz = 1;
        if (hz > 20000)
            hz = 20000;
        q8 = mia_note_q8_from_hz(hz);
        st->note = (unsigned char)(q8 >> 8);
        if (st->note < 1)
            st->note = 1;
        if (st->note > 127)
            st->note = 127;
        st->hz = (unsigned short)hz;
        if (wasRest) {
            if (st->amp == 0)
                st->amp = 128;
            if (st->pan == 0)
                st->pan = 128;
            if (st->dur == 0)
                st->dur = 200;
            if (st->sus == 0)
                st->sus = 40;
        }
        return;
    }
    if (is_note_col(a->col)) {
        if (*p == MIA_NOTE_TIE) {
            if (delta < 0)
                put_note(a, 127);
            return;
        }
        if (*p == MIA_NOTE_REST) {
            if (delta > 0) {
                if (a->song.ch[a->ch].instrument == MIA_NOISE)
                    put_note(a, 127);
                else
                    put_note(a, 1);
            }
            return;
        }
        v = (int)(*p) + delta;
        if (v < 1)
            v = 1;
        if (v > 127)
            v = 127;
        put_note(a, (unsigned char)v);
        return;
    }
    v = (int)(*p) + delta;
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    *p = (unsigned char)v;
}

static int first_other_lfo(int self)
{
    int t;

    if (self < 0)
        self = 0;
    t = MIA_CHANNELS;
    if (t - MIA_CHANNELS == self)
        t++;
    if (t >= MIA_CHANNELS + MIA_LFOS)
        t = MIA_CHANNELS;
    return t;
}

static int neighbor_bars(int barsQ, int dir, int big)
{
    static const int fine[5] = {1, 2, 4, 8, 16};
    int i;
    int v;

    if (barsQ < 1)
        barsQ = 1;
    if (dir < 0)
        dir = -1;
    else
        dir = 1;
    if (big) {
        v = barsQ + dir * 64;
        if (v < 16)
            v = (dir < 0) ? 8 : 16;
        if (v > 1024)
            v = 1024;
        return v;
    }
    if (barsQ < 16 || (barsQ == 16 && dir < 0)) {
        for (i = 0; i < 5; i++) {
            if (fine[i] == barsQ) {
                i += dir;
                if (i < 0)
                    i = 0;
                if (i > 4)
                    i = 4;
                return fine[i];
            }
        }
        if (dir < 0) {
            for (i = 4; i >= 0; i--) {
                if (fine[i] < barsQ)
                    return fine[i];
            }
            return 1;
        }
        for (i = 0; i < 5; i++) {
            if (fine[i] > barsQ)
                return fine[i];
        }
        return 16;
    }
    v = barsQ + dir * 16;
    if (v < 16)
        v = 16;
    if (v > 1024)
        v = 1024;
    return v;
}

static void cycle_lfo(App *a, int delta)
{
    MiaLfo *lfo;
    int d;
    int step;
    int v;

    commit_digits(a);
    lfo = cur_lfo(a);
    d = (delta < 0) ? -1 : 1;
    step = delta;
    if (step < 0)
        step = -step;
    if (step < 1)
        step = 1;
    if (a->col == 0) {
        if (!track_is_lfo(lfo->track)) {
            v = (int)lfo->track + d;
            if (v < 0)
                v = MIA_CHANNELS - 1;
            if (v >= MIA_CHANNELS)
                v = 0;
            lfo->track = (unsigned char)v;
        }
    } else if (a->col == 1) {
        v = (int)lfo->shape + d;
        if (v < 0)
            v = MIA_LFO_ISAW;
        if (v > MIA_LFO_ISAW)
            v = MIA_LFO_SINE;
        lfo->shape = (unsigned char)v;
    } else if (a->col == 2) {
        lfo->mode = (unsigned char)(lfo->mode == MIA_LFO_MS ? MIA_LFO_BAR : MIA_LFO_MS);
    } else if (a->col == 3) {
        if (lfo->mode == MIA_LFO_BAR) {
            lfo->barsQ = (unsigned short)neighbor_bars(lfo->barsQ, d, step >= 10);
        } else {
            if (step >= 10)
                v = (int)lfo->ms + (delta < 0 ? -50 : 50);
            else
                v = (int)lfo->ms + delta;
            if (v < 10)
                v = 10;
            if (v > MIA_LFO_MAX_MS)
                v = MIA_LFO_MAX_MS;
            lfo->ms = (unsigned short)v;
        }
    } else if (a->col == 4) {
        v = (int)lfo->depth + delta;
        if (v < 0)
            v = 0;
        if (v > 255)
            v = 255;
        lfo->depth = (unsigned char)v;
    } else if (a->col == 5) {
        if (track_is_lfo(lfo->track)) {
            if (d > 0) {
                lfo->track = 0;
                lfo->dest = MIA_DEST_PITCH;
            } else {
                lfo->track = 0;
                lfo->dest = MIA_DEST_DUR;
            }
        } else {
            v = (int)lfo->dest + d;
            if (v >= MIA_DEST_COUNT) {
                lfo->track = (unsigned char)first_other_lfo(a->lfo);
                lfo->dest = 0;
            } else if (v < 0) {
                lfo->track = (unsigned char)first_other_lfo(a->lfo);
                lfo->dest = 2;
            } else {
                lfo->dest = (unsigned char)v;
            }
        }
    } else if (a->col == 6) {
        if (track_is_lfo(lfo->track))
            lfo->track = (unsigned char)step_track(lfo->track, a->lfo, d);
    } else if (a->col == 7) {
        v = (int)lfo->dest + d;
        if (v < 0)
            v = 2;
        if (v > 2)
            v = 0;
        lfo->dest = (unsigned char)v;
    }
}

static MiaEnv *cur_env(App *a)
{
    if (a->env < 0)
        a->env = 0;
    if (a->env >= MIA_ENVS)
        a->env = MIA_ENVS - 1;
    return &a->song.env[a->env];
}

static int next_env_dest(int dest, int dir)
{
    static const int order[] = {
        MIA_DEST_PITCH, MIA_DEST_VOL, MIA_DEST_PAN, MIA_DEST_P4, MIA_DEST_CUT
    };
    int i;
    int n;

    n = 0;
    for (i = 0; i < 5; i++) {
        if (order[i] == dest)
            n = i;
    }
    n += dir;
    if (n < 0)
        n = 4;
    if (n > 4)
        n = 0;
    return order[n];
}

static void cycle_env(App *a, int delta)
{
    MiaEnv *env;
    int d;
    int step;
    int v;

    commit_digits(a);
    env = cur_env(a);
    clamp_env(env);
    d = (delta < 0) ? -1 : 1;
    step = delta;
    if (step < 0)
        step = -step;
    if (a->col == 0) {
        v = (int)env->track + d;
        if (v < 0)
            v = MIA_CHANNELS - 1;
        if (v >= MIA_CHANNELS)
            v = 0;
        env->track = (unsigned char)v;
    } else if (a->col == 1) {
        v = (int)env->atkMs + ((step >= 10) ? d * 50 : d);
        if (v < 0)
            v = 0;
        if (v > 4000)
            v = 4000;
        env->atkMs = (unsigned short)v;
    } else if (a->col == 2) {
        v = (int)env->relMs + ((step >= 10) ? d * 50 : d);
        if (v < 0)
            v = 0;
        if (v > 30000)
            v = 30000;
        env->relMs = (unsigned short)v;
    } else if (a->col == 3) {
        v = (int)env->depth + ((step >= 10) ? d * 10 : d);
        if (v < 0)
            v = 0;
        if (v > 255)
            v = 255;
        env->depth = (unsigned char)v;
    } else {
        env->dest = (unsigned char)next_env_dest(env->dest, d);
    }
}

static void cycle_filter(App *a)
{
    MiaStep *st;

    if (!on_seq(a) || a->row < 0 || a->row >= edit_of(a)->length)
        return;
    st = &edit_of(a)->step[a->row];
    st->filt = (unsigned char)((st->filt + 1) % 3);
    a->col = COL_FL;
    a->knob = -1;
    if (st->filt == 1)
        hint(a, "Low pass");
    else if (st->filt == 2)
        hint(a, "High pass");
    else
        hint(a, "Filter off");
}

static void clear_cell(App *a)
{
    unsigned char *p;

    a->digits = -1;
    a->digitN = 0;
    if (on_seq(a) && cm_slot(a->col) >= 0) {
        int slot;

        slot = cm_slot(a->col);
        if (a->row >= 0 && a->row < edit_of(a)->length) {
            edit_of(a)->step[a->row].cmd[slot] = MIA_CMD_NONE;
            edit_of(a)->step[a->row].cmdArg[slot] = 0;
        }
        return;
    }
    if (on_seq(a) && a->col == COL_FL) {
        if (a->row >= 0 && a->row < edit_of(a)->length)
            edit_of(a)->step[a->row].filt = 0;
        return;
    }
    if (on_env(a)) {
        MiaEnv *env;

        env = cur_env(a);
        if (a->col == 1)
            env->atkMs = 0;
        else if (a->col == 2)
            env->relMs = 0;
        else if (a->col == 3)
            env->depth = 0;
        return;
    }
    if (on_seq(a) && (a->col == COL_SU || a->col == COL_DU)) {
        set_gate_ms(a, 0);
        return;
    }
    p = field_ptr(a);
    if (p == NULL)
        return;
    *p = 0;
    if (a->col == 0 && a->row >= 0 && a->row < edit_of(a)->length)
        edit_of(a)->step[a->row].hz = 0;
}

static void hold_cell(App *a)
{
    unsigned short *p;

    if (!on_seq(a) || (a->col != COL_SU && a->col != COL_DU))
        return;
    a->digits = -1;
    a->digitN = 0;
    p = gate_ptr(a);
    if (p == NULL)
        return;
    *p = MIA_GATE_HOLD;
}

static void copy_cell(App *a)
{
    unsigned char *p;
    MiaLfo *lfo;

    commit_digits(a);
    if (on_help(a))
        return;
    if (on_lfo(a)) {
        lfo = cur_lfo(a);
        if (a->col == 0)
            a->copyNum = lfo->track;
        else if (a->col == 1)
            a->copyNum = lfo->shape;
        else if (a->col == 2)
            a->copyNum = lfo->mode;
        else if (a->col == 3)
            a->copyNum = (lfo->mode == MIA_LFO_BAR) ? lfo->barsQ : lfo->ms;
        else if (a->col == 4)
            a->copyNum = lfo->depth;
        else
            a->copyNum = lfo->dest;
        a->haveCell = 2;
        hint(a, "Copied");
        return;
    }
    if (on_seq(a) && (a->col == COL_SU || a->col == COL_DU)) {
        unsigned short *gp;

        gp = gate_ptr(a);
        if (gp == NULL)
            return;
        a->copyNum = *gp;
        a->haveCell = 1;
        hint(a, "Copied");
        return;
    }
    p = field_ptr(a);
    if (p == NULL)
        return;
    a->copyNum = *p;
    a->haveCell = 1;
    hint(a, "Copied");
}

static void paste_cell(App *a)
{
    unsigned char *p;
    MiaLfo *lfo;
    int v;

    commit_digits(a);
    if (on_help(a))
        return;
    if (a->haveCell == 0) {
        hint(a, "Nothing copied");
        return;
    }
    v = a->copyNum;
    if (on_lfo(a)) {
        if (a->haveCell != 2) {
            hint(a, "That copy is a sequencer value");
            return;
        }
        lfo = cur_lfo(a);
        if (a->col == 0) {
            if (v < 0)
                v = 0;
            if (v >= track_limit())
                v = track_limit() - 1;
            if (v == MIA_CHANNELS + a->lfo)
                v = 0;
            lfo->track = (unsigned char)v;
            if (track_is_lfo(v) && lfo->dest > 2)
                lfo->dest = 0;
        } else if (a->col == 1) {
            if (v < 0)
                v = 0;
            if (v > MIA_LFO_ISAW)
                v = MIA_LFO_ISAW;
            lfo->shape = (unsigned char)v;
        } else if (a->col == 2) {
            lfo->mode = (unsigned char)(v ? MIA_LFO_BAR : MIA_LFO_MS);
        } else if (a->col == 3) {
            if (lfo->mode == MIA_LFO_BAR) {
                if (v < 1)
                    v = 1;
                if (v > 1024)
                    v = 1024;
                lfo->barsQ = (unsigned short)v;
            } else {
                if (v < 10)
                    v = 10;
                if (v > MIA_LFO_MAX_MS)
                    v = MIA_LFO_MAX_MS;
                lfo->ms = (unsigned short)v;
            }
        } else if (a->col == 4) {
            if (v < 0)
                v = 0;
            if (v > 255)
                v = 255;
            lfo->depth = (unsigned char)v;
        } else {
            if (v < 0)
                v = 0;
            if (track_is_lfo(lfo->track)) {
                if (v > 2)
                    v = 2;
            } else if (v >= MIA_DEST_COUNT) {
                v = MIA_DEST_COUNT - 1;
            }
            lfo->dest = (unsigned char)v;
        }
        hint(a, "Pasted");
        return;
    }
    if (a->haveCell != 1) {
        hint(a, "That copy is an LFO value");
        return;
    }
    if (on_seq(a) && (a->col == COL_SU || a->col == COL_DU)) {
        unsigned short *gp;
        int max;

        gp = gate_ptr(a);
        if (gp == NULL)
            return;
        if (v == MIA_GATE_HOLD) {
            *gp = MIA_GATE_HOLD;
            hint(a, "Pasted");
            return;
        }
        max = gate_max(a);
        if (v < 1)
            v = 1;
        if (v > max)
            v = max;
        *gp = (unsigned short)v;
        hint(a, "Pasted");
        return;
    }
    p = field_ptr(a);
    if (p == NULL)
        return;
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    *p = (unsigned char)v;
    hint(a, "Pasted");
}

static void copy_line(App *a)
{
    commit_digits(a);
    if (on_help(a))
        return;
    if (on_lfo(a)) {
        a->lfoCopy = *cur_lfo(a);
        a->haveLfo = 1;
        hint(a, "Copied LFO");
        return;
    }
    if (on_env(a)) {
        a->envCopy = *cur_env(a);
        a->haveEnv = 1;
        hint(a, "Copied envelope");
        return;
    }
    if (a->row < 0 || a->row >= edit_of(a)->length)
        return;
    a->lineCopy = edit_of(a)->step[a->row];
    a->haveLine = 1;
    hint(a, "Copied line");
}

static void paste_line(App *a)
{
    commit_digits(a);
    if (on_help(a))
        return;
    if (on_lfo(a)) {
        if (!a->haveLfo) {
            hint(a, "No LFO copied");
            return;
        }
        *cur_lfo(a) = a->lfoCopy;
        hint(a, "Pasted LFO");
        return;
    }
    if (on_env(a)) {
        if (!a->haveEnv) {
            hint(a, "No envelope copied");
            return;
        }
        *cur_env(a) = a->envCopy;
        clamp_env(cur_env(a));
        hint(a, "Pasted envelope");
        return;
    }
    if (!a->haveLine) {
        hint(a, "No line copied");
        return;
    }
    if (a->row < 0 || a->row >= edit_of(a)->length)
        return;
    edit_of(a)->step[a->row] = a->lineCopy;
    hint(a, "Pasted line");
}

static void toggle_mute(App *a)
{
    int ch;

    ch = a->ch;
    if (on_lfo(a)) {
        ch = cur_lfo(a)->track;
        if (track_is_lfo(ch)) {
            hint(a, "That LFO aims at another LFO");
            return;
        }
    }
    if (on_mix(a) && a->row >= 0 && a->row < MIA_CHANNELS)
        ch = a->row;
    if (ch < 0 || ch >= MIA_CHANNELS)
        ch = 0;
    a->song.ch[ch].mute = a->song.ch[ch].mute ? 0 : 1;
    store_scene_mix(a);
    hint(a, a->song.ch[ch].mute ? "Triggers muted" : "Triggers on");
}

static int step_inst(int v, int dir)
{
    if (dir > 0)
        v++;
    else
        v--;
    if (v < 0)
        v = MIA_INST_COUNT - 1;
    if (v >= MIA_INST_COUNT)
        v = 0;
    return v;
}

static void cycle_instrument(App *a, int dir)
{
    MiaKit *kit;
    MiaChannel *ch;
    int i;
    int v;

    i = a->ch;
    if (on_kit(a) && a->kit >= 0 && a->kit < MIA_CHANNELS)
        i = a->kit;
    if (i < 0 || i >= MIA_CHANNELS)
        i = 0;
    ch = &a->song.ch[i];
    kit = scene_kit(a, i);
    v = kit->used ? (int)kit->instrument : (int)ch->instrument;
    v = step_inst(v, dir);
    kit->used = 1;
    kit->instrument = (unsigned char)v;
    ch->instrument = (unsigned char)v;
    hint(a, mia_inst_name(v));
}

static void toggle_solo(App *a)
{
    MiaChannel *ch;

    if (a->ch < 0 || a->ch >= MIA_CHANNELS)
        return;
    ch = &a->song.ch[a->ch];
    ch->solo = ch->solo ? 0 : 1;
    store_scene_mix(a);
    hint(a, ch->solo ? "Solo" : "Solo off");
}

static void add_row(App *a)
{
    int n;

    n = edit_of(a)->length;
    if (n >= MIA_MAX_ROWS)
        return;
    memset(&edit_of(a)->step[n], 0, sizeof(MiaStep));
    edit_of(a)->length = (unsigned short)(n + 1);
    a->row = n;
    clamp_cursor(a);
    reveal(a);
}

static void remove_row(App *a)
{
    if (edit_of(a)->length > 1)
        edit_of(a)->length = (unsigned short)(edit_of(a)->length - 1);
    clamp_cursor(a);
    reveal(a);
}

static void cycle_div(App *a, int dir)
{
    int d;

    d = a->song.ch[a->ch].divIndex;
    if (dir < 0)
        d = (d <= 0) ? MIA_DIV_COUNT - 1 : d - 1;
    else
        d = (d + 1) % MIA_DIV_COUNT;
    a->song.ch[a->ch].divIndex = (unsigned char)d;
}

static void cycle_inst(App *a)
{
    int i;
    MiaKit *kit;

    i = on_kit(a) ? a->kit : a->ch;
    if (i < 0 || i >= MIA_KITS)
        return;
    kit = scene_kit(a, i);
    kit->used = 1;
    kit->instrument = (unsigned char)step_inst((int)kit->instrument, 1);
    if (i < MIA_CHANNELS)
        a->song.ch[i].instrument = kit->instrument;
}

static void nudge_master(App *a, int hundredths)
{
    int u;

    u = unit_of((int)a->song.master) + hundredths;
    if (u < 0)
        u = 0;
    if (u > 100)
        u = 100;
    a->song.master = (unsigned char)byte_of_unit(u);
}

static void nudge_slide(App *a, int delta)
{
    int s;

    s = (int)a->song.slideMs + delta;
    if (s < 0)
        s = 0;
    if (s > 2000)
        s = 2000;
    a->song.slideMs = (unsigned short)s;
}

static void nudge_bpm(App *a, int deltaBpm)
{
    int t;

    if (a->jamOn && a->extClock) {
        hint(a, "Jam Sync sets the tempo");
        return;
    }
    t = (int)a->clock.tempo_x100 + deltaBpm * 100;
    if (t < JAM_TEMPO_MIN)
        t = JAM_TEMPO_MIN;
    if (t > JAM_TEMPO_MAX)
        t = JAM_TEMPO_MAX;
    remember_bpm(a, (unsigned int)t);
}

static int knob_max(const App *a)
{
    /* 0 vol, 1 bpm, 2 slide, 3 scene, 5 meter, 6 nudge, 7 jam. 4 stays the kit field. */
    if (on_seq(a) || on_scene(a) || on_chain(a) || on_kit(a))
        return 7;
    return 2;
}

static void nudge_scene_knob(App *a, int delta)
{
    int s;

    s = a->scene + delta;
    if (s < 0)
        s = 0;
    if (s >= MIA_SCENES)
        s = MIA_SCENES - 1;
    launch_scene_at(a, s, 0);
}

static void nudge_kit_knob(App *a, int delta)
{
    int k;

    if (!on_seq(a))
        return;
    k = (int)edit_of(a)->kit + delta;
    if (k < 0)
        k = 0;
    if (k > MIA_KITS)
        k = MIA_KITS;
    edit_of(a)->kit = (unsigned char)k;
    if (k == 0)
        hint(a, "Pattern uses the channel instrument");
    else
        hint(a, "Pattern uses that kit");
}

static void nudge_meter(App *a, int delta);
static void nudge_ms(App *a, int deltaMs);

static int side_step(int knob, int dir)
{
    int i;

    for (i = 0; i < 9; i++) {
        if (kSide[i] == knob)
            break;
    }
    if (i > 8)
        i = 0;
    i += dir < 0 ? -1 : 1;
    if (i < 0)
        i = 0;
    if (i > 8)
        i = 8;
    return kSide[i];
}

static void nudge_knob(App *a, int small, int delta)
{
    int step;

    step = small ? delta : delta * 10;
    if (a->knob == 1)
        nudge_bpm(a, step);
    else if (a->knob == 2)
        nudge_slide(a, step);
    else if (a->knob == 3)
        nudge_scene_knob(a, step);
    else if (a->knob == 4)
        nudge_kit_knob(a, delta);
    else if (a->knob == 5)
        nudge_meter(a, step);
    else if (a->knob == 6)
        nudge_ms(a, small ? delta : delta * 10);
    else if (a->knob == 7) {
        a->jamOn = a->jamOn ? 0 : 1;
        hint(a, a->jamOn ? "Jam Sync on" : "Jam Sync off");
    }     else if (a->knob == 8)
        cycle_instrument(a, delta);
    else if (a->knob == 9) {
        a->keyOct += delta > 0 ? 1 : -1;
        if (a->keyOct < 0)
            a->keyOct = 0;
        if (a->keyOct > 8)
            a->keyOct = 8;
        hint(a, "Octave");
    } else if (a->knob == 0)
        nudge_master(a, small ? delta : delta * 5);
    else
        nudge_master(a, step);
}

static void nudge_meter(App *a, int delta)
{
    int m;

    if (a->jamOn && a->extClock) {
        hint(a, "Jam Sync sets the clock");
        return;
    }
    m = (int)a->clock.beats_per_bar + delta;
    if (m < 2)
        m = 2;
    if (m > 8)
        m = 8;
    jam_set_meter(&a->clock, (unsigned int)m);
}

static void nudge_ms(App *a, int deltaMs)
{
    if (a->jamOn && a->extClock) {
        hint(a, "Jam Sync sets the clock");
        return;
    }
    jam_nudge_local(&a->clock, (long)deltaMs * 1000L);
}

static void nudge_jam(App *a, int delta)
{
    if (a->col == 1)
        nudge_meter(a, delta);
    else if (a->col == 2)
        nudge_ms(a, delta);
    else
        nudge_bpm(a, delta);
}

static void nudge_mix(App *a, int delta)
{
    int v;

    if (a->row < 0)
        a->row = 0;
    if (a->row >= MIA_CHANNELS)
        a->row = MIA_CHANNELS - 1;
    if (a->col == 1) {
        nudge_mix_pan(&a->song.ch[a->row].mixPan, delta);
        return;
    }
    v = (int)a->song.ch[a->row].mixVol + delta;
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    a->song.ch[a->row].mixVol = (unsigned char)v;
}

static void move_mix(App *a, int dRow, int dCol)
{
    commit_digits(a);
    a->row += dRow;
    a->col += dCol;
    clamp_cursor(a);
}

static int note_octave_step(const App *a)
{
    if (!on_seq(a) || !is_note_col(a->col))
        return 0;
    if (a->song.ch[a->ch].instrument == MIA_NOISE)
        return 1;
    if (a->col == 0 && a->song.ch[a->ch].hzMode)
        return 0;
    return 1;
}

static void play_from_row(App *a, int row)
{
    unsigned long long now;
    int c;
    int length;
    char msg[48];

    now = app_now();
    if (a->jamOn && a->extClock) {
        hint(a, "Start and stop are on Jam Sync.");
        return;
    }
    if (on_seq(a)) {
        length = edit_of(a)->length;
        if (length < 1)
            length = 1;
        if (row < 0)
            row = 0;
        if (row >= length)
            row = length - 1;
    } else if (row < 0) {
        row = 0;
    }
    /* A one-step rewind is ignored as clock jitter. Clearing haveStep
       makes this row play on the next buffer. Transport is not stopped. */
    a->engine.restartRows = 0;
    jam_reanchor(&a->clock,
        mia_mb_of_step((unsigned long)row, a->song.ch[a->ch].divIndex), now);
    if (!a->clock.running)
        jam_start(&a->clock, now);
    for (c = 0; c < MIA_CHANNELS; c++) {
        a->engine.voice[c].haveStep = 0;
        a->song.ch[c].patOrigin = 0;
    }
    if (row == 0)
        hint(a, "From the first step");
    else {
        snprintf(msg, sizeof msg, "From step %d", row);
        hint(a, msg);
    }
}

static void toggle_local(App *a)
{
    unsigned long long now;

    now = app_now();
    if (a->jamOn && a->extClock) {
        hint(a, "Start and stop are on Jam Sync.");
        return;
    }
    if (a->clock.running)
        jam_stop(&a->clock, now);
    else {
        /* The clock is already sitting on the paused step. */
        jam_start(&a->clock, now);
        hint(a, "Continuing");
    }
}

static int wav_pat_len(const MiaChannel *ch, int pat)
{
    int n;

    if (pat < 0 || pat >= MIA_PATTERNS)
        pat = 0;
    n = (int)ch->pat[pat].length;
    if (n < 1)
        n = 1;
    if (n > MIA_MAX_ROWS)
        n = MIA_MAX_ROWS;
    return n;
}

/* Millibeats for one pass of the longest pattern in the scene. */
static unsigned long wav_pass_mb(const App *a)
{
    unsigned long longest;
    int scene;
    int c;

    longest = 0;
    scene = a->wavScene;
    if (scene < 0)
        scene = 0;
    if (scene >= MIA_SCENES)
        scene = MIA_SCENES - 1;
    for (c = 0; c < MIA_CHANNELS; c++) {
        const MiaChannel *ch;
        unsigned long mb;
        int pat;

        ch = &a->song.ch[c];
        pat = (int)a->song.scenePat[scene][c];
        mb = mia_mb_of_step((unsigned long)wav_pat_len(ch, pat), ch->divIndex);
        if (mb > longest)
            longest = mb;
    }
    if (longest < 1)
        longest = 1;
    return longest;
}

static long wav_play_frames(const App *a)
{
    unsigned long long mb;
    unsigned int tempo;
    long frames;
    long cap;
    int scene;

    scene = a->wavScene;
    if (scene < 0)
        scene = 0;
    if (scene >= MIA_SCENES)
        scene = MIA_SCENES - 1;
    tempo = a->song.sceneTempo[scene];
    if (tempo < 2000u)
        tempo = 2000u;
    if (tempo > 40000u)
        tempo = 40000u;
    mb = (unsigned long long)wav_pass_mb(a) * (unsigned long long)a->wavLoops;
    frames = (long)((mb * 44100ULL * 6ULL) / (unsigned long long)tempo);
    cap = 44100L * 600L;
    if (frames > cap)
        frames = cap;
    if (frames < 1)
        frames = 1;
    return frames;
}

static void wav_file_name(const App *a, char *dst, int dstLen)
{
    const char *s;
    int n;
    int i;

    s = a->wavName;
    if (s[0] == 0)
        s = "wav-export.wav";
    n = 0;
    for (i = 0; s[i] != 0 && n < dstLen - 5; i++) {
        char c;

        c = s[i];
        if (c == '/' || c == '\\')
            continue;
        dst[n++] = c;
    }
    dst[n] = 0;
    if (n < 4 || strcasecmp(dst + n - 4, ".wav") != 0) {
        if (n + 4 < dstLen)
            memcpy(dst + n, ".wav", 5);
    }
}

static int join_path(char *dst, int dstLen, const char *dir, const char *name);

static void wav_path(const App *a, char *dst, int dstLen)
{
    char name[64];
    const char *dir;

    wav_file_name(a, name, (int)sizeof name);
    dir = a->wavDir;
    if (dir[0] == 0 || strcmp(dir, ".") == 0) {
        snprintf(dst, (size_t)dstLen, "%s", name);
        return;
    }
    if (join_path(dst, dstLen, dir, name) != 0)
        snprintf(dst, (size_t)dstLen, "%s", name);
}

static void put_le16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void put_le32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void wav_show(App *a, int pct);

static void export_wav(App *a)
{
    MiaSong *copy;
    MiaEngine *eng;
    MiaClockPos pos;
    FILE *fp;
    short *chunk;
    unsigned char hdr[44];
    unsigned char *bytes;
    char path[PATH_MAX];
    char msg[96];
    long play;
    long tail;
    long left;
    long total;
    unsigned long dataBytes;
    int c;
    int scene;
    enum { CHUNK = 2048 };

    wav_path(a, path, (int)sizeof path);
    if (path[0] == 0) {
        hint(a, "Name the file first");
        return;
    }
    scene = a->wavScene;
    if (scene < 0)
        scene = 0;
    if (scene >= MIA_SCENES)
        scene = MIA_SCENES - 1;
    play = wav_play_frames(a);
    tail = (long)a->wavTail * 44100L;
    if (tail < 0)
        tail = 0;
    if (play + tail > 44100L * 600L)
        tail = 44100L * 600L - play;
    if (tail < 0)
        tail = 0;
    copy = (MiaSong *)malloc(sizeof *copy);
    eng = (MiaEngine *)malloc(sizeof *eng);
    chunk = (short *)malloc(sizeof(short) * (size_t)CHUNK * 2u);
    bytes = (unsigned char *)malloc((size_t)CHUNK * 4u);
    if (copy == NULL || eng == NULL || chunk == NULL || bytes == NULL) {
        free(copy);
        free(eng);
        free(chunk);
        free(bytes);
        hint(a, "Not enough memory to export");
        return;
    }
    *copy = a->song;
    copy->curScene = (unsigned char)scene;
    copy->tempo = copy->sceneTempo[scene];
    if (copy->tempo < 2000u)
        copy->tempo = 2000u;
    if (copy->tempo > 40000u)
        copy->tempo = 40000u;
    for (c = 0; c < MIA_CHANNELS; c++) {
        int i;
        int pat;

        pat = (int)copy->scenePat[scene][c];
        if (pat < 0 || pat >= MIA_PATTERNS)
            pat = 0;
        copy->ch[c].playPat = (unsigned char)pat;
        copy->ch[c].nextPat = MIA_PAT_NONE;
        copy->ch[c].patOrigin = 0;
        copy->ch[c].chainRow = 0;
        copy->ch[c].chainLeft = 0;
        for (i = 0; i < MIA_CHAIN; i++)
            copy->ch[c].chain[i].times = 0;
    }
    mia_engine_init(eng, copy, a->noise);
    memset(&pos, 0, sizeof pos);
    fp = fopen(path, "wb");
    if (fp == NULL) {
        free(bytes);
        free(chunk);
        free(eng);
        free(copy);
        hint(a, "Could not write that file");
        return;
    }
    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, "RIFF", 4);
    memcpy(hdr + 8, "WAVE", 4);
    memcpy(hdr + 12, "fmt ", 4);
    put_le32(hdr + 16, 16);
    put_le16(hdr + 20, 1);
    put_le16(hdr + 22, 2);
    put_le32(hdr + 24, 44100);
    put_le32(hdr + 28, 44100UL * 4UL);
    put_le16(hdr + 32, 4);
    put_le16(hdr + 34, 16);
    memcpy(hdr + 36, "data", 4);
    if (fwrite(hdr, 1, 44, fp) != 44) {
        fclose(fp);
        free(bytes);
        free(chunk);
        free(eng);
        free(copy);
        hint(a, "Could not write that file");
        return;
    }
    dataBytes = 0;
    total = play + tail;
    left = play;
    a->wavPct = -1;
    wav_show(a, 0);
    while (left > 0 || tail > 0) {
        int n;
        int i;
        int running;
        long part;

        if (left > 0) {
            part = left;
            running = 1;
        } else {
            part = tail;
            running = 0;
        }
        n = CHUNK;
        if ((long)n > part)
            n = (int)part;
        mia_render(eng, chunk, n, &pos, copy->tempo, a->meter ? a->meter : 4, running);
        for (i = 0; i < n * 2; i++) {
            put_le16(bytes + i * 2, (unsigned)(unsigned short)chunk[i]);
        }
        if (fwrite(bytes, 4, (size_t)n, fp) != (size_t)n) {
            fclose(fp);
            free(bytes);
            free(chunk);
            free(eng);
            free(copy);
            a->wavPct = -1;
            hint(a, "Could not write that file");
            return;
        }
        dataBytes += (unsigned long)n * 4UL;
        if (left > 0)
            left -= n;
        else
            tail -= n;
        if (total > 0) {
            int pct;

            pct = (int)(((total - left - tail) * 100L) / total);
            if (pct > 99)
                pct = 99;
            wav_show(a, pct);
        }
    }
    put_le32(hdr + 4, dataBytes + 36UL);
    put_le32(hdr + 40, dataBytes);
    if (fseek(fp, 0, SEEK_SET) == 0)
        fwrite(hdr, 1, 44, fp);
    fclose(fp);
    free(bytes);
    free(chunk);
    free(eng);
    free(copy);
    a->wavPct = -1;
    snprintf(msg, sizeof msg, "Wrote %s, %ld s", path, (total + 22050L) / 44100L);
    hint(a, msg);
    if (a->paint != 0)
        a->paint(a->paintArg);
}

static void wav_show(App *a, int pct)
{
    char msg[32];

    if (pct < 0)
        pct = 0;
    if (pct > 99)
        pct = 99;
    if (pct == a->wavPct)
        return;
    a->wavPct = pct;
    snprintf(msg, sizeof msg, "Writing %d%%", pct);
    hint(a, msg);
    if (a->paint != 0)
        a->paint(a->paintArg);
}

static void wav_field_text(const App *a, char *dst, int cap)
{
    if (cap < 1)
        return;
    dst[0] = 0;
    if (a->row == 0)
        snprintf(dst, (size_t)cap, "%d", a->wavScene + 1);
    else if (a->row == 1)
        snprintf(dst, (size_t)cap, "%d", a->wavLoops);
    else if (a->row == 2)
        snprintf(dst, (size_t)cap, "%d", a->wavTail);
    else if (a->row == 4)
        snprintf(dst, (size_t)cap, "%s", a->wavName[0] ? a->wavName : "wav-export.wav");
}

static void wav_clamp_caret(App *a)
{
    char text[64];
    int n;

    wav_field_text(a, text, (int)sizeof text);
    n = (int)strlen(text);
    if (n < 1)
        n = 1;
    if (a->wavCaret < 0)
        a->wavCaret = 0;
    if (a->wavCaret > n - 1)
        a->wavCaret = n - 1;
}

static void wav_take_number(App *a, const char *text)
{
    int n;
    int i;
    int cap;

    n = 0;
    for (i = 0; text[i] >= '0' && text[i] <= '9'; i++)
        n = n * 10 + (text[i] - '0');
    if (a->row == 0)
        cap = 16;
    else if (a->row == 1)
        cap = 32;
    else
        cap = 30;
    if (a->row == 2) {
        if (n < 0)
            n = 0;
        if (n > cap)
            n = cap;
        a->wavTail = n;
    } else if (a->row == 1) {
        if (n < 1)
            n = 1;
        if (n > cap)
            n = cap;
        a->wavLoops = n;
    } else {
        if (n < 1)
            n = 1;
        if (n > cap)
            n = cap;
        a->wavScene = n - 1;
    }
    a->digits = -1;
    a->digitN = 0;
}

/* A digit that would make more than two characters, or a number past
   the field's maximum, starts the number over. That is the same rule
   as typing the value without the cursor. */
static void wav_edit_number(App *a, int ch, int del)
{
    char text[16];
    char next[16];
    int n;
    int at;
    int cap;
    int val;
    int i;

    wav_field_text(a, text, (int)sizeof text);
    n = (int)strlen(text);
    at = a->wavCaret;
    if (at < 0)
        at = 0;
    if (at > n)
        at = n;
    if (del) {
        if (n < 1)
            return;
        if (at >= n)
            at = n - 1;
        memmove(text + at, text + at + 1, (size_t)(n - at));
        a->wavCaret = at > 0 ? at - 1 : 0;
        wav_take_number(a, text);
        wav_clamp_caret(a);
        return;
    }
    if (n > 0 && at < n)
        at = at + 1;
    if (n + 1 >= (int)sizeof next)
        return;
    memcpy(next, text, (size_t)at);
    next[at] = (char)ch;
    memcpy(next + at + 1, text + at, (size_t)(n - at + 1));
    val = 0;
    for (i = 0; next[i] >= '0' && next[i] <= '9'; i++)
        val = val * 10 + (next[i] - '0');
    cap = (a->row == 0) ? 16 : (a->row == 1) ? 32 : 30;
    if (i > 2 || val > cap) {
        next[0] = (char)ch;
        next[1] = 0;
        a->wavCaret = 0;
    } else
        a->wavCaret = at;
    wav_take_number(a, next);
    wav_clamp_caret(a);
}

static void wav_insert(char *text, size_t cap, int *caret, int ch)
{
    size_t n;
    int at;

    n = strlen(text);
    if (n + 1 >= cap)
        return;
    at = *caret;
    if (at < 0)
        at = 0;
    if (n > 0 && at < (int)n)
        at = at + 1;
    if (at > (int)n)
        at = (int)n;
    memmove(text + at + 1, text + at, n - (size_t)at + 1);
    text[at] = (char)ch;
    *caret = at;
}

static void wav_erase(char *text, int *caret)
{
    size_t n;
    int at;

    n = strlen(text);
    at = *caret;
    if (n == 0)
        return;
    if (at < 0)
        at = 0;
    if (at >= (int)n)
        at = (int)n - 1;
    memmove(text + at, text + at + 1, n - (size_t)at);
    *caret = at > 0 ? at - 1 : 0;
}

static void wav_nudge(App *a, int delta)
{
    a->digits = -1;
    a->digitN = 0;
    if (a->row == 0) {
        a->wavScene += delta;
        if (a->wavScene < 0)
            a->wavScene = 0;
        if (a->wavScene >= MIA_SCENES)
            a->wavScene = MIA_SCENES - 1;
    } else if (a->row == 1) {
        a->wavLoops += delta;
        if (a->wavLoops < 1)
            a->wavLoops = 1;
        if (a->wavLoops > 32)
            a->wavLoops = 32;
    } else if (a->row == 2) {
        a->wavTail += delta;
        if (a->wavTail < 0)
            a->wavTail = 0;
        if (a->wavTail > 30)
            a->wavTail = 30;
    }
    wav_clamp_caret(a);
}

static void wav_type_digit(App *a, int d)
{
    int n;
    int cap;

    if (a->row == 4) {
        if (a->field)
            wav_insert(a->wavName, sizeof a->wavName, &a->wavCaret, '0' + d);
        return;
    }
    if (a->row == 3)
        return;
    if (a->field && a->row <= 2) {
        wav_edit_number(a, '0' + d, 0);
        return;
    }
    cap = (a->row == 0) ? 16 : (a->row == 1) ? 32 : 30;
    if (a->digits < 0 || a->digitN <= 0)
        n = d;
    else
        n = a->digits * 10 + d;
    if (n > cap || a->digitN >= 2)
        n = d;
    a->digits = n;
    a->digitN = (n >= 10) ? 2 : 1;
    if (a->row == 0) {
        if (n < 1)
            n = 1;
        a->wavScene = n - 1;
    } else if (a->row == 1) {
        if (n < 1)
            n = 1;
        a->wavLoops = n;
    } else {
        a->wavTail = n;
    }
}

static int wav_name_char(int ch)
{
    if (ch >= 'a' && ch <= 'z')
        return 1;
    if (ch >= 'A' && ch <= 'Z')
        return 1;
    if (ch == '.' || ch == '-' || ch == '_')
        return 1;
    return 0;
}

static int wav_dir_char(int ch)
{
    if (wav_name_char(ch))
        return 1;
    if (ch == '/' || ch == ' ' || ch == '~')
        return 1;
    return 0;
}

static void picker_start(App *a, int mode);
static void default_folder(char *dst, size_t dstLen);

static void wav_key(App *a, const KeyIn *k)
{
    int ch;
    int step;

    ch = (k->kind == KEYIN_CHAR) ? k->ch : -1;
    if (k->kind == KEYIN_ESCAPE && a->field) {
        a->digits = -1;
        a->digitN = 0;
        a->field = 0;
        return;
    }
    if (k->kind == KEYIN_ESCAPE) {
        int back;

        back = a->wavBack;
        if (back < 0 || back == PAGE_WAV)
            back = 0;
        goto_page(a, back);
        return;
    }
    if (k->kind == KEYIN_UP || k->kind == KEYIN_DOWN) {
        step = (k->kind == KEYIN_UP) ? 1 : -1;
        if (a->field || k->meta) {
            wav_nudge(a, step);
            return;
        }
        a->digits = -1;
        a->digitN = 0;
        a->row += (k->kind == KEYIN_DOWN) ? 1 : -1;
        if (a->row < 0)
            a->row = 0;
        if (a->row > 4)
            a->row = 4;
        return;
    }
    if (k->kind == KEYIN_LEFT || k->kind == KEYIN_RIGHT) {
        if (a->field && (a->row <= 2 || a->row == 4)) {
            wav_clamp_caret(a);
            a->wavCaret += (k->kind == KEYIN_RIGHT) ? 1 : -1;
            wav_clamp_caret(a);
            return;
        }
        if (!a->field && !k->meta)
            return;
        step = (k->kind == KEYIN_RIGHT) ? 10 : -10;
        if (a->row == 0)
            step = (step > 0) ? 1 : -1;
        wav_nudge(a, step);
        return;
    }
    if (k->kind == KEYIN_RETURN) {
        if (a->row == 3) {
            a->digits = -1;
            a->digitN = 0;
            a->field = 0;
            picker_start(a, PICK_DIR);
            return;
        }
        if (a->field) {
            a->digits = -1;
            a->digitN = 0;
            a->field = 0;
            a->wavCaret = 0;
            hint(a, "Moving");
        } else {
            a->field = 1;
            a->digits = -1;
            a->digitN = 0;
            {
                char text[64];

                wav_field_text(a, text, (int)sizeof text);
                a->wavCaret = (int)strlen(text);
            }
            if (a->wavCaret > 0)
                a->wavCaret--;
            hint(a, "Editing");
        }
        return;
    }
    if ((ch == 'o' || ch == 'O') && !k->shift && !k->ctrl && !k->meta && !a->field
            && a->row != 4) {
        picker_start(a, PICK_DIR);
        return;
    }
    if (k->kind == KEYIN_DELETE && a->field && a->row == 4) {
        wav_erase(a->wavName, &a->wavCaret);
        return;
    }
    if (k->kind == KEYIN_DELETE && a->field && a->row <= 2) {
        wav_edit_number(a, 0, 1);
        return;
    }
    if (a->row == 3)
        return;
    if (ch >= '0' && ch <= '9' && !k->ctrl && !k->meta) {
        wav_type_digit(a, ch - '0');
        return;
    }
    if (a->field && a->row == 4 && wav_name_char(ch) && !k->ctrl && !k->meta)
        wav_insert(a->wavName, sizeof a->wavName, &a->wavCaret, ch);
}

static void goto_page(App *a, int page)
{
    if (page < 0 || page == a->page)
        return;
    if (page == PAGE_SET) {
        if (a->page != PAGE_HELP && a->page != PAGE_SET && a->page != PAGE_WAV)
            a->backPage = a->page;
    }
    if (page == PAGE_HELP && a->page != PAGE_HELP)
        a->helpBack = a->page;
    if (page == PAGE_WAV && a->page != PAGE_WAV)
        a->wavBack = a->page;
    commit_digits(a);
    a->page = page;
    a->knob = -1;
    a->field = 0;
    a->digits = -1;
    a->digitN = 0;
    if (page >= 0 && page < MIA_CHANNELS)
        a->ch = page;
    if (page == PAGE_KIT) {
        if (a->ch < 0 || a->ch >= MIA_CHANNELS)
            a->kit = 0;
        else
            a->kit = a->ch;
    }
    if (page == PAGE_INS)
        a->col = 0;
    if (page == PAGE_WAV) {
        a->row = 0;
        a->wavScene = a->scene;
        if (a->wavLoops < 1)
            a->wavLoops = 1;
        if (a->wavName[0] == 0)
            snprintf(a->wavName, sizeof a->wavName, "wav-export.wav");
    }
    clamp_cursor(a);
}

static void open_this_kit(App *a, int row)
{
    if (!on_kit(a) && a->ch >= 0 && a->ch < MIA_CHANNELS)
        a->kit = a->ch;
    a->kitRow = row;
    a->kitCol = 0;
    goto_page(a, PAGE_KIT);
}

/* 1 through 8, with no shift. Shift is a page, unless a number is being typed. */
static int channel_page(int ch, int shift)
{
    if (shift)
        return -1;
    if (ch >= '1' && ch <= '8')
        return ch - '1';
    return -1;
}

static int join_path(char *dst, int dstLen, const char *dir, const char *name)
{
    int n;

    if (strcmp(dir, "/") == 0)
        n = snprintf(dst, (size_t)dstLen, "/%s", name);
    else
        n = snprintf(dst, (size_t)dstLen, "%s/%s", dir, name);
    if (n < 0 || n >= dstLen)
        return -1;
    return 0;
}

static void parent_dir(char *dir)
{
    char *slash;
    size_t n;

    n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') {
        dir[n - 1] = 0;
        n--;
    }
    slash = strrchr(dir, '/');
    if (slash == NULL)
        return;
    if (slash == dir)
        dir[1] = 0;
    else
        *slash = 0;
}

static int ent_before(const Ent *a, const Ent *b)
{
    if (strcmp(a->name, "..") == 0)
        return 1;
    if (strcmp(b->name, "..") == 0)
        return 0;
    if (a->dir != b->dir)
        return a->dir > b->dir;
    return strcasecmp(a->name, b->name) < 0;
}

static void sort_ents(Ent *e, int n)
{
    int i;
    int j;

    for (i = 1; i < n; i++) {
        Ent key;

        key = e[i];
        j = i;
        while (j > 0 && ent_before(&key, &e[j - 1])) {
            e[j] = e[j - 1];
            j--;
        }
        e[j] = key;
    }
}

static int name_ok(const char *text, const char *name)
{
    if (text[0] == 0)
        return 1;
    if (strcmp(name, "..") == 0)
        return 0;
    return strstr(name, text) != NULL;
}

static void picker_reload(App *a)
{
    DIR *dir;
    struct dirent *de;
    int n;

    n = 0;
    dir = opendir(a->pick.dir);
    if (dir == NULL) {
        a->pick.count = 0;
        hint(a, "Could not open that folder");
        return;
    }
    while ((de = readdir(dir)) != NULL && n < PICK_MAX) {
        char path[PATH_MAX];
        struct stat st;
        int isDir;

        if (strcmp(de->d_name, ".") == 0)
            continue;
        if (de->d_name[0] == '.' && strcmp(de->d_name, "..") != 0)
            continue;
        if (a->pick.mode != PICK_SAVE && !name_ok(a->pick.text, de->d_name))
            continue;
        if (strlen(de->d_name) > 255)
            continue;
        isDir = 0;
        if (strcmp(de->d_name, "..") == 0)
            isDir = 1;
        else if (join_path(path, (int)sizeof path, a->pick.dir, de->d_name) == 0
                && stat(path, &st) == 0 && S_ISDIR(st.st_mode))
            isDir = 1;
        snprintf(a->pick.ents[n].name, sizeof a->pick.ents[n].name, "%s", de->d_name);
        a->pick.ents[n].dir = isDir;
        n++;
    }
    closedir(dir);
    sort_ents(a->pick.ents, n);
    a->pick.count = n;
    if (a->pick.sel >= n)
        a->pick.sel = n - 1;
    if (a->pick.sel < 0)
        a->pick.sel = 0;
    if (a->pick.top > a->pick.sel)
        a->pick.top = a->pick.sel;
}

static void picker_start(App *a, int mode)
{
    commit_digits(a);
    memset(&a->pick, 0, sizeof a->pick);
    a->pick.on = 1;
    a->pick.mode = mode;
    if (mode == PICK_WAV && a->sampleDir[0] != 0)
        snprintf(a->pick.dir, sizeof a->pick.dir, "%s", a->sampleDir);
    else if (mode == PICK_DIR && a->wavDir[0] != 0)
        snprintf(a->pick.dir, sizeof a->pick.dir, "%s", a->wavDir);
    else if ((mode == PICK_SAVE || mode == PICK_OPEN) && a->projDir[0] != 0)
        snprintf(a->pick.dir, sizeof a->pick.dir, "%s", a->projDir);
    else
        default_folder(a->pick.dir, sizeof a->pick.dir);
    if (mode == PICK_SAVE) {
        if (a->projName[0] != 0)
            snprintf(a->pick.text, sizeof a->pick.text, "%s", a->projName);
        else
            snprintf(a->pick.text, sizeof a->pick.text, "new-project");
        a->pick.focusName = 1;
    }
    if (mode == PICK_DIR)
        a->pick.focusName = 1;
    picker_reload(a);
}

static void enter_listed(App *a, const char *name)
{
    char next[PATH_MAX];
    char *full;

    if (strcmp(name, "..") == 0) {
        parent_dir(a->pick.dir);
    } else if (join_path(next, (int)sizeof next, a->pick.dir, name) == 0) {
        full = realpath(next, NULL);
        if (full != NULL) {
            snprintf(a->pick.dir, sizeof a->pick.dir, "%s", full);
            free(full);
        } else {
            snprintf(a->pick.dir, sizeof a->pick.dir, "%s", next);
        }
    }
    a->pick.sel = 0;
    a->pick.top = 0;
    picker_reload(a);
    if (a->pick.mode == PICK_WAV && a->pick.dir[0] != 0) {
        snprintf(a->sampleDir, sizeof a->sampleDir, "%s", a->pick.dir);
        snprintf(a->song.sampleDir, sizeof a->song.sampleDir, "%s", a->pick.dir);
    }
}

/* Export and save start here until a project remembers another folder. */
static void default_folder(char *dst, size_t dstLen)
{
    const char *env;
    struct stat st;
    static const char downloads[] = "/Users/albert/Downloads";

    if (dst == 0 || dstLen < 2)
        return;
    env = getenv("MIA_DIR");
    if (env != 0 && env[0] != 0 && stat(env, &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(dst, dstLen, "%s", env);
        return;
    }
    if (stat(downloads, &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(dst, dstLen, "%s", downloads);
        return;
    }
    if (getcwd(dst, dstLen) == NULL)
        snprintf(dst, dstLen, ".");
}

static void split_path(const char *path, char *dir, int dirLen, char *name, int nameLen)
{
    const char *slash;

    if (dirLen < 1 || nameLen < 1)
        return;
    dir[0] = 0;
    name[0] = 0;
    if (path == 0 || path[0] == 0)
        return;
    slash = strrchr(path, '/');
    if (slash == NULL) {
        if (getcwd(dir, (size_t)dirLen) == NULL)
            snprintf(dir, (size_t)dirLen, ".");
        snprintf(name, (size_t)nameLen, "%s", path);
        return;
    }
    if (slash == path)
        snprintf(dir, (size_t)dirLen, "/");
    else {
        int n;

        n = (int)(slash - path);
        if (n >= dirLen)
            n = dirLen - 1;
        memcpy(dir, path, (size_t)n);
        dir[n] = 0;
    }
    snprintf(name, (size_t)nameLen, "%s", slash + 1);
}

static void remember_project(App *a, const char *path)
{
    split_path(path, a->projDir, (int)sizeof a->projDir, a->projName, (int)sizeof a->projName);
}

static void paths_to_song(App *a)
{
    snprintf(a->song.exportDir, sizeof a->song.exportDir, "%s", a->wavDir);
    snprintf(a->song.exportName, sizeof a->song.exportName, "%s", a->wavName);
    snprintf(a->song.projectDir, sizeof a->song.projectDir, "%s", a->projDir);
    snprintf(a->song.projectName, sizeof a->song.projectName, "%s", a->projName);
    snprintf(a->song.sampleDir, sizeof a->song.sampleDir, "%s", a->sampleDir);
}

static void paths_from_song(App *a)
{
    if (a->song.exportDir[0] != 0)
        snprintf(a->wavDir, sizeof a->wavDir, "%s", a->song.exportDir);
    else
        default_folder(a->wavDir, sizeof a->wavDir);
    if (a->song.exportName[0] != 0)
        snprintf(a->wavName, sizeof a->wavName, "%s", a->song.exportName);
    else
        snprintf(a->wavName, sizeof a->wavName, "wav-export.wav");
    if (a->song.projectDir[0] != 0)
        snprintf(a->projDir, sizeof a->projDir, "%s", a->song.projectDir);
    if (a->song.projectName[0] != 0)
        snprintf(a->projName, sizeof a->projName, "%s", a->song.projectName);
    if (a->song.sampleDir[0] != 0)
        snprintf(a->sampleDir, sizeof a->sampleDir, "%s", a->song.sampleDir);
}

static void write_project(App *a, const char *path)
{
    long need;
    unsigned char *buf;
    FILE *f;
    size_t nw;
    int rc;
    char err[64];

    commit_digits(a);
    store_scene_mix(a);
    {
        int s;
        unsigned int t;

        s = heard_scene(a);
        t = clamp_bpm(a->song.sceneTempo[s]);
        a->song.sceneTempo[s] = (unsigned short)t;
        a->song.tempo = (unsigned short)t;
    }
    remember_project(a, path);
    paths_to_song(a);
    need = mia_song_bytes(&a->song);
    if (need < 1) {
        hint(a, "Could not save");
        return;
    }
    buf = (unsigned char *)malloc((size_t)need);
    if (buf == NULL) {
        hint(a, "Not enough memory");
        return;
    }
    rc = mia_song_export(&a->song, buf, need);
    pthread_mutex_unlock(&a->mu);
    err[0] = 0;
    if (rc != 0) {
        snprintf(err, sizeof err, "Could not save");
    } else {
        f = fopen(path, "wb");
        if (f == NULL) {
            snprintf(err, sizeof err, "Could not write that file");
        } else {
            nw = fwrite(buf, 1, (size_t)need, f);
            if (fclose(f) != 0 || nw != (size_t)need)
                snprintf(err, sizeof err, "Could not write that file");
        }
    }
    free(buf);
    pthread_mutex_lock(&a->mu);
    if (err[0] != 0) {
        hint(a, err);
        return;
    }
    a->pick.on = 0;
    a->engine.hear = 0;
    hint(a, "Saved");
}

static void read_project(App *a, const char *path)
{
    unsigned char *buf;
    long size;
    FILE *f;
    MiaSong *neu;
    short *samples[MIA_CHANNELS];
    unsigned long frames[MIA_CHANNELS];
    unsigned char chans[MIA_CHANNELS];
    char err[64];
    int i;
    int rc;

    pthread_mutex_unlock(&a->mu);
    err[0] = 0;
    buf = NULL;
    neu = NULL;
    for (i = 0; i < MIA_CHANNELS; i++)
        samples[i] = NULL;
    f = fopen(path, "rb");
    if (f == NULL) {
        snprintf(err, sizeof err, "Could not open that file");
        goto done;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        snprintf(err, sizeof err, "Could not read that file");
        goto done;
    }
    size = ftell(f);
    if (size < 32 || size > 256L * 1024L * 1024L) {
        fclose(f);
        if (size < 32)
            snprintf(err, sizeof err, "That file is empty");
        else
            snprintf(err, sizeof err, "Could not read that file");
        goto done;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        snprintf(err, sizeof err, "Could not read that file");
        goto done;
    }
    buf = (unsigned char *)malloc((size_t)size);
    if (buf == NULL || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        snprintf(err, sizeof err, buf == NULL ? "Not enough memory" : "Could not read that file");
        goto done;
    }
    fclose(f);
    if (mia_song_sample_frames(buf, size, frames, chans, err, (int)sizeof err) != 0) {
        if (strcmp(err, "Not a MIA SEQ file") == 0)
            snprintf(err, sizeof err, "That is a sample or another file. ctrl-O opens a project.");
        else if (err[0] == 0)
            snprintf(err, sizeof err, "Could not read that file");
        goto done;
    }
    for (i = 0; i < MIA_CHANNELS; i++) {
        if (frames[i] == 0)
            continue;
        samples[i] = (short *)malloc(frames[i] * (chans[i] >= 2 ? 2UL : 1UL) * sizeof(short));
        if (samples[i] == NULL) {
            snprintf(err, sizeof err, "Not enough memory");
            goto done;
        }
    }
    neu = (MiaSong *)malloc(sizeof *neu);
    if (neu == NULL) {
        snprintf(err, sizeof err, "Not enough memory");
        goto done;
    }
    rc = mia_song_import(neu, buf, size, samples, err, (int)sizeof err);
    if (rc != 0) {
        release_samples(neu);
        free(neu);
        neu = NULL;
        if (err[0] == 0)
            snprintf(err, sizeof err, "Could not read that file");
    }
done:
    free(buf);
    pthread_mutex_lock(&a->mu);
    if (neu == NULL) {
        for (i = 0; i < MIA_CHANNELS; i++)
            free(samples[i]);
        hint(a, err[0] ? err : "Could not read that file");
        return;
    }
    release_samples(&a->song);
    a->song = *neu;
    paths_from_song(a);
    remember_project(a, path);
    a->scene = a->song.curScene;
    if (a->scene < 0 || a->scene >= MIA_SCENES)
        a->scene = 0;
    free(neu);
    mia_engine_init(&a->engine, &a->song, a->noise);
    jam_set_tempo(&a->clock, a->song.tempo, app_now());
    a->knob = -1;
    a->digits = -1;
    a->digitN = 0;
    a->row = 0;
    a->top = 0;
    a->pick.on = 0;
    a->engine.hear = 0;
    clamp_cursor(a);
    hint(a, "Opened");
}

static void base_name(const char *path, char *dst, int n)
{
    const char *slash;
    int i;

    slash = strrchr(path, '/');
    if (slash != NULL)
        path = slash + 1;
    i = 0;
    while (path[i] != 0 && i < n - 1) {
        dst[i] = path[i];
        i++;
    }
    dst[i] = 0;
}

static short *read_wav(const char *path, long *outFrames, int *truncated,
    char *err, int errLen, char *name, int nameLen, int *outChans)
{
    FILE *f;
    long size;
    unsigned char *raw;
    short *mono;
    long cap;
    long frames;
    int chans;
    int rc;

    *outFrames = 0;
    *truncated = 0;
    err[0] = 0;
    name[0] = 0;
    if (outChans != 0)
        *outChans = 1;
    f = fopen(path, "rb");
    if (f == NULL) {
        snprintf(err, (size_t)errLen, "Could not open that file");
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        snprintf(err, (size_t)errLen, "Could not read that file");
        return NULL;
    }
    size = ftell(f);
    if (size < 44) {
        fclose(f);
        snprintf(err, (size_t)errLen, "Could not read that file");
        return NULL;
    }
    if (size > 16L * 1024L * 1024L) {
        fclose(f);
        snprintf(err, (size_t)errLen, "Wav is too long");
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        snprintf(err, (size_t)errLen, "Could not read that file");
        return NULL;
    }
    raw = (unsigned char *)malloc((size_t)size);
    if (raw == NULL) {
        fclose(f);
        snprintf(err, (size_t)errLen, "Not enough memory");
        return NULL;
    }
    if (fread(raw, 1, (size_t)size, f) != (size_t)size) {
        free(raw);
        fclose(f);
        snprintf(err, (size_t)errLen, "Could not read that file");
        return NULL;
    }
    fclose(f);
    cap = 30L * (long)MIA_RATE;
    mono = (short *)malloc((size_t)cap * 2 * sizeof(short));
    if (mono == NULL) {
        free(raw);
        snprintf(err, (size_t)errLen, "Not enough memory");
        return NULL;
    }
    frames = 0;
    chans = 1;
    rc = mia_wav_decode(raw, size, mono, cap, &frames, &chans, err, errLen);
    free(raw);
    if (rc != 0 || frames < 1) {
        free(mono);
        if (err[0] == 0)
            snprintf(err, (size_t)errLen, "Could not read that wav");
        return NULL;
    }
    base_name(path, name, nameLen);
    *outFrames = frames;
    *truncated = frames >= cap;
    if (outChans != 0)
        *outChans = chans >= 2 ? 2 : 1;
    return mono;
}

static int zone_filled(const MiaZone *z)
{
    return z != 0 && z->sample != 0 && z->sampleFrames != 0 && z->lo >= 1 && z->lo <= z->hi;
}

static int zones_any(const MiaZone *z)
{
    int i;

    for (i = 0; i < MIA_ZONES; i++) {
        if (zone_filled(&z[i]))
            return 1;
    }
    return 0;
}

/* The map you are looking at. A kit with samples of its own wins, because
   that is the sound the track plays. */
static MiaZone *map_zones(App *a)
{
    int i;

    if (on_kit(a)) {
        i = a->kit;
        if (i < 0 || i >= MIA_KITS)
            i = 0;
        return scene_kit(a, i)->zone;
    }
    i = a->ch;
    if (i < 0 || i >= MIA_CHANNELS)
        i = 0;
    if (i < MIA_KITS && scene_kit(a, i)->instrument == MIA_WAV && zones_any(scene_kit(a, i)->zone))
        return scene_kit(a, i)->zone;
    return a->song.ch[i].zone;
}

/* Scenes share a buffer until one of them loads a different file.
   Freeing is safe only after the last scene has let go of it. */
static int pcm_held(const MiaSong *s, const short *pcm)
{
    int sc;
    int i;
    int z;

    if (s == 0 || pcm == 0)
        return 0;
    for (i = 0; i < MIA_CHANNELS; i++) {
        if (s->ch[i].sample == pcm)
            return 1;
        for (z = 0; z < MIA_ZONES; z++) {
            if (s->ch[i].zone[z].sample == pcm)
                return 1;
        }
    }
    for (sc = 0; sc < MIA_SCENES; sc++) {
        for (i = 0; i < MIA_KITS; i++) {
            if (s->kit[sc][i].sample == pcm)
                return 1;
            for (z = 0; z < MIA_ZONES; z++) {
                if (s->kit[sc][i].zone[z].sample == pcm)
                    return 1;
            }
        }
    }
    return 0;
}

static void clear_one_zone(App *a, MiaZone *z)
{
    short *old;

    old = (short *)z->sample;
    z->sample = 0;
    z->sampleFrames = 0;
    z->sampleCh = 0;
    z->lo = 0;
    z->hi = 0;
    z->root = 0;
    z->drum = 0;
    z->fileName[0] = 0;
    if (old != 0 && !pcm_held(&a->song, old))
        free(old);
}

static void clear_zone_bank(App *a, MiaZone *z)
{
    int i;

    for (i = 0; i < MIA_ZONES; i++)
        clear_one_zone(a, &z[i]);
}

static void place_zone(MiaZone *z, short *pcm, unsigned long frames, int chans, const char *name)
{
    int note;

    z->sample = pcm;
    z->sampleFrames = frames;
    z->sampleCh = (unsigned char)(chans >= 2 ? 2 : 1);
    memset(z->fileName, 0, sizeof z->fileName);
    snprintf(z->fileName, sizeof z->fileName, "%s", name);
    note = mia_note_from_name(name);
    if (note >= 1) {
        z->lo = z->hi = z->root = (unsigned char)note;
        z->drum = 1;
    } else {
        z->lo = 1;
        z->hi = 127;
        z->root = 60;
        z->drum = 0;
    }
}

static int load_slot(const MiaZone *z, int prefer, int replace)
{
    int i;

    if (prefer < 0 || prefer >= MIA_ZONES)
        prefer = 0;
    if (replace)
        return prefer;
    if (!zone_filled(&z[prefer]))
        return prefer;
    for (i = 0; i < MIA_ZONES; i++) {
        if (!zone_filled(&z[i]))
            return i;
    }
    return prefer;
}

static void nudge_zone_edge(App *a, int hiEdge, int dir)
{
    MiaZone *z;
    int v;
    char lo[8];
    char hi[8];
    char msg[48];

    if (a->zone < 0)
        a->zone = 0;
    if (a->zone >= MIA_ZONES)
        a->zone = MIA_ZONES - 1;
    z = &map_zones(a)[a->zone];
    if (z->lo < 1 || z->hi < z->lo) {
        z->lo = 60;
        z->hi = 60;
        z->root = 60;
        z->drum = 1;
    }
    if (hiEdge) {
        v = (int)z->hi + dir;
        if (v < (int)z->lo)
            v = (int)z->lo;
        if (v > 127)
            v = 127;
        z->hi = (unsigned char)v;
    } else {
        v = (int)z->lo + dir;
        if (v < 1)
            v = 1;
        if (v > (int)z->hi)
            v = (int)z->hi;
        z->lo = (unsigned char)v;
    }
    z->drum = (z->lo == z->hi) ? 1 : 0;
    if (z->root < z->lo || z->root > z->hi)
        z->root = z->lo;
    note_text(lo, (int)sizeof lo, z->lo);
    note_text(hi, (int)sizeof hi, z->hi);
    if (z->lo == z->hi)
        snprintf(msg, sizeof msg, "Drum %s", lo);
    else
        snprintf(msg, sizeof msg, "Keys %s-%s", lo, hi);
    hint(a, msg);
}

static void audition_zone(App *a)
{
    MiaZone *bank;
    MiaZone *z;
    int i;
    int note;
    int ch;

    ch = a->ch;
    if (on_kit(a) && a->kit >= 0 && a->kit < MIA_CHANNELS)
        ch = a->kit;
    if (ch < 0 || ch >= MIA_CHANNELS)
        ch = 0;
    bank = map_zones(a);
    z = &bank[a->zone >= 0 && a->zone < MIA_ZONES ? a->zone : 0];
    if (!zone_filled(z)) {
        z = 0;
        for (i = 0; i < MIA_ZONES; i++) {
            if (zone_filled(&bank[i])) {
                z = &bank[i];
                a->zone = i;
                break;
            }
        }
    }
    if (z == 0) {
        const short *pcm;
        unsigned long frames;
        int span;

        pcm = a->song.ch[ch].sample;
        frames = a->song.ch[ch].sampleFrames;
        span = a->song.ch[ch].sampleCh;
        if ((pcm == 0 || frames == 0) && ch < MIA_KITS) {
            pcm = scene_kit(a, ch)->sample;
            frames = scene_kit(a, ch)->sampleFrames;
            span = scene_kit(a, ch)->sampleCh;
        }
        if (pcm == 0 || frames == 0) {
            hint(a, "No sample");
            return;
        }
        mia_preview_wav(&a->engine, ch, pcm, frames, span >= 2 ? 2 : 1);
        hint(a, "Audition");
        return;
    }
    note = z->root >= 1 ? (int)z->root : (int)z->lo;
    if (note < 1)
        note = 60;
    if (note > 127)
        note = 127;
    mia_preview(&a->engine, ch, (unsigned char)note);
    hint(a, z->drum || z->lo == z->hi ? "Audition drum" : "Audition");
}

static void load_wav_path(App *a, const char *path)
{
    short *mono;
    long frames;
    int truncated;
    char err[64];
    char name[32];
    int ch;
    int chans;
    int slot;
    int note;
    MiaZone *bank;
    char msg[80];
    char noteName[8];

    ch = a->ch;
    chans = 1;
    pthread_mutex_unlock(&a->mu);
    mono = read_wav(path, &frames, &truncated, err, (int)sizeof err, name, 32, &chans);
    pthread_mutex_lock(&a->mu);
    if (mono == NULL) {
        hint(a, err[0] ? err : "Could not read that wav");
        return;
    }
    if (a->pick.dir[0] != 0) {
        snprintf(a->sampleDir, sizeof a->sampleDir, "%s", a->pick.dir);
        snprintf(a->song.sampleDir, sizeof a->song.sampleDir, "%s", a->pick.dir);
    }
    bank = map_zones(a);
    slot = load_slot(bank, a->zone, on_ins(a) || on_kit(a));
    clear_one_zone(a, &bank[slot]);
    place_zone(&bank[slot], mono, (unsigned long)frames, chans, name);
    a->zone = slot;
    if (on_kit(a)) {
        if (a->kit >= 0 && a->kit < MIA_KITS) {
            scene_kit(a, a->kit)->instrument = MIA_WAV;
            scene_kit(a, a->kit)->used = 1;
        }
    } else {
        if (ch < 0 || ch >= MIA_CHANNELS)
            ch = 0;
        a->song.ch[ch].instrument = MIA_WAV;
        if (ch < MIA_KITS) {
            scene_kit(a, ch)->instrument = MIA_WAV;
            scene_kit(a, ch)->used = 1;
        }
    }
    a->pick.on = 0;
    a->engine.hear = 0;
    note = mia_note_from_name(name);
    if (truncated)
        snprintf(msg, sizeof msg, "Loaded the first 30 seconds");
    else if (note >= 1) {
        note_text(noteName, (int)sizeof noteName, (unsigned char)note);
        snprintf(msg, sizeof msg, "Loaded %s on %s", name, noteName);
    } else
        snprintf(msg, sizeof msg, "Loaded %s on every key", name);
    hint(a, msg);
}

static void clear_legacy(App *a, const short **sample, unsigned long *frames,
    unsigned char *chans, char *name)
{
    short *old;

    old = (short *)*sample;
    *sample = 0;
    *frames = 0;
    if (chans != 0)
        *chans = 0;
    if (name != 0)
        name[0] = 0;
    if (old != 0 && !pcm_held(&a->song, old))
        free(old);
}

static void clear_wav(App *a)
{
    int i;

    if (on_ins(a)) {
        if (a->zone < 0 || a->zone >= MIA_ZONES)
            a->zone = 0;
        clear_one_zone(a, &map_zones(a)[a->zone]);
        hint(a, "Cleared sample");
        return;
    }
    clear_zone_bank(a, map_zones(a));
    if (on_kit(a)) {
        i = a->kit;
        if (i >= 0 && i < MIA_KITS && scene_kit(a, i)->sample != 0)
            clear_legacy(a, &scene_kit(a, i)->sample, &scene_kit(a, i)->sampleFrames,
                &scene_kit(a, i)->sampleCh, scene_kit(a, i)->fileName);
    } else {
        i = a->ch;
        if (i < 0 || i >= MIA_CHANNELS)
            i = 0;
        if (a->song.ch[i].sample != 0)
            clear_legacy(a, &a->song.ch[i].sample, &a->song.ch[i].sampleFrames,
                &a->song.ch[i].sampleCh, a->song.ch[i].fileName);
    }
    hint(a, "Cleared wav");
}

static void save_current(App *a)
{
    char path[PATH_MAX];

    if (a->pick.text[0] == 0 || strcmp(a->pick.text, ".") == 0
            || strcmp(a->pick.text, "..") == 0 || strchr(a->pick.text, '/') != NULL) {
        hint(a, "Name the project");
        return;
    }
    if (join_path(path, (int)sizeof path, a->pick.dir, a->pick.text) != 0) {
        hint(a, "Path is too long");
        return;
    }
    write_project(a, path);
}

static void open_current(App *a)
{
    char path[PATH_MAX];
    Ent *e;

    if (a->pick.sel < 0 || a->pick.sel >= a->pick.count)
        return;
    e = &a->pick.ents[a->pick.sel];
    if (e->dir) {
        enter_listed(a, e->name);
        return;
    }
    if (join_path(path, (int)sizeof path, a->pick.dir, e->name) != 0) {
        hint(a, "Path is too long");
        return;
    }
    if (a->pick.mode == PICK_WAV)
        load_wav_path(a, path);
    else
        read_project(a, path);
}

static void audition_file(App *a)
{
    char path[PATH_MAX];
    char err[80];
    char name[32];
    short *pcm;
    long frames;
    int truncated;
    int chans;
    int ch;

    if (a->pick.sel < 0 || a->pick.sel >= a->pick.count)
        return;
    if (a->pick.ents[a->pick.sel].dir) {
        hint(a, "That is a folder");
        return;
    }
    if (join_path(path, (int)sizeof path, a->pick.dir, a->pick.ents[a->pick.sel].name) != 0) {
        hint(a, "Path is too long");
        return;
    }
    chans = 1;
    pcm = read_wav(path, &frames, &truncated, err, (int)sizeof err, name, (int)sizeof name, &chans);
    if (pcm == NULL) {
        hint(a, err[0] != 0 ? err : "Not a sample");
        return;
    }
    free(a->hearPcm);
    a->hearPcm = pcm;
    a->hearFrames = (unsigned long)frames;
    ch = a->ch;
    if (on_kit(a) && a->kit >= 0 && a->kit < MIA_CHANNELS)
        ch = a->kit;
    if (ch < 0 || ch >= MIA_CHANNELS)
        ch = 0;
    mia_preview_wav(&a->engine, ch, pcm, a->hearFrames, chans);
    hint(a, truncated ? "Audition, first 30 seconds" : "Audition");
}

static int nav_dir(int ch);

/* The save name follows the file under the cursor. Folders stay out of it. */
static void note_highlighted(App *a)
{
    Ent *e;

    if (a->pick.mode != PICK_SAVE || a->pick.focusName)
        return;
    if (a->pick.sel < 0 || a->pick.sel >= a->pick.count)
        return;
    e = &a->pick.ents[a->pick.sel];
    if (e->dir)
        return;
    snprintf(a->pick.text, sizeof a->pick.text, "%s", e->name);
}

static void pick_clamp_caret(App *a)
{
    int n;

    n = (int)strlen(a->pick.text);
    if (n < 1)
        n = 1;
    if (a->pick.caret < 0)
        a->pick.caret = 0;
    if (a->pick.caret > n - 1)
        a->pick.caret = n - 1;
}

static void pick_begin_edit(App *a)
{
    a->pick.editing = 1;
    a->pick.focusName = 1;
    a->pick.caret = (int)strlen(a->pick.text);
    if (a->pick.caret > 0)
        a->pick.caret--;
    hint(a, "Editing");
}

static void pick_end_edit(App *a)
{
    a->pick.editing = 0;
    a->pick.caret = 0;
    hint(a, "Moving");
}

static int save_editing(const App *a)
{
    return a->pick.mode == PICK_SAVE && a->pick.editing;
}

static void picker_key(App *a, const KeyIn *k)
{
    int ch;
    KeyIn local;

    local = *k;
    /* Letters type into the save name. i j k l navigate only when it is closed. */
    if (local.kind == KEYIN_CHAR && !local.ctrl && !local.meta && !save_editing(a)) {
        int dir;

        dir = nav_dir(local.ch);
        if (dir != 0)
            local.kind = dir;
    }
    k = &local;

    if (k->kind == KEYIN_ESCAPE) {
        if (save_editing(a)) {
            pick_end_edit(a);
            return;
        }
        a->pick.on = 0;
        a->engine.hear = 0;
        return;
    }
    if (save_editing(a) && (k->kind == KEYIN_UP || k->kind == KEYIN_DOWN))
        return;
    if (k->kind == KEYIN_UP || k->kind == KEYIN_DOWN) {
        int named;

        named = a->pick.mode == PICK_SAVE || a->pick.mode == PICK_DIR;
        if (named && k->kind == KEYIN_UP && a->pick.focusName)
            return;
        if (named && k->kind == KEYIN_DOWN && a->pick.focusName) {
            a->pick.focusName = 0;
            if (a->pick.sel < 0)
                a->pick.sel = 0;
            if (a->pick.count > 0 && a->pick.sel >= a->pick.count)
                a->pick.sel = a->pick.count - 1;
            note_highlighted(a);
            return;
        }
        if (named && k->kind == KEYIN_UP && !a->pick.focusName
                && (a->pick.count < 1 || a->pick.sel <= 0)) {
            a->pick.focusName = 1;
            return;
        }
        a->pick.focusName = 0;
        if (a->pick.count < 1)
            return;
        if (k->kind == KEYIN_UP)
            a->pick.sel--;
        else
            a->pick.sel++;
        if (a->pick.sel < 0)
            a->pick.sel = 0;
        if (a->pick.sel >= a->pick.count)
            a->pick.sel = a->pick.count - 1;
        note_highlighted(a);
        return;
    }
    if (k->kind == KEYIN_LEFT) {
        if (save_editing(a)) {
            a->pick.caret--;
            pick_clamp_caret(a);
            return;
        }
        enter_listed(a, "..");
        return;
    }
    if (k->kind == KEYIN_RIGHT) {
        if (save_editing(a)) {
            a->pick.caret++;
            pick_clamp_caret(a);
            return;
        }
        if (a->pick.sel >= 0 && a->pick.sel < a->pick.count
                && a->pick.ents[a->pick.sel].dir)
            enter_listed(a, a->pick.ents[a->pick.sel].name);
        return;
    }
    if (k->kind == KEYIN_RETURN) {
        if (a->pick.mode == PICK_DIR && (k->shift || a->pick.focusName)) {
            snprintf(a->wavDir, sizeof a->wavDir, "%s", a->pick.dir);
            a->pick.on = 0;
            hint(a, "Export folder");
            return;
        }
        if (a->pick.mode == PICK_SAVE) {
            if (a->pick.editing) {
                pick_end_edit(a);
                return;
            }
            if (a->pick.focusName) {
                pick_begin_edit(a);
                return;
            }
            if (a->pick.sel < 0 || a->pick.sel >= a->pick.count)
                return;
            if (a->pick.ents[a->pick.sel].dir) {
                enter_listed(a, a->pick.ents[a->pick.sel].name);
                return;
            }
            snprintf(a->pick.text, sizeof a->pick.text, "%s", a->pick.ents[a->pick.sel].name);
            a->pick.focusName = 1;
            a->pick.editing = 0;
            return;
        }
        if (a->pick.sel < 0 || a->pick.sel >= a->pick.count)
            return;
        if (a->pick.ents[a->pick.sel].dir) {
            enter_listed(a, a->pick.ents[a->pick.sel].name);
            return;
        }
        if (a->pick.mode == PICK_DIR)
            return;
        open_current(a);
        return;
    }
    if (k->kind == KEYIN_DELETE) {
        size_t n;

        if (save_editing(a)) {
            wav_erase(a->pick.text, &a->pick.caret);
            pick_clamp_caret(a);
            return;
        }
        if (a->pick.mode == PICK_SAVE && a->pick.focusName)
            return;
        n = strlen(a->pick.text);
        if (n > 0) {
            a->pick.text[n - 1] = 0;
            a->pick.sel = 0;
            picker_reload(a);
            return;
        }
        enter_listed(a, "..");
        return;
    }
    ch = (k->kind == KEYIN_CHAR) ? k->ch : -1;
    if (a->pick.mode == PICK_WAV && (ch == 'a' || ch == 'A')
            && !k->shift && !k->ctrl && !k->meta) {
        audition_file(a);
        return;
    }
    if (ch < 32 || ch > 126 || k->ctrl || k->meta)
        return;
    if (a->pick.mode == PICK_SAVE) {
        if (!a->pick.editing || ch == '/')
            return;
        wav_insert(a->pick.text, sizeof a->pick.text, &a->pick.caret, ch);
        pick_clamp_caret(a);
        return;
    }
}

static void queue_pattern(App *a, MiaChannel *ch, int pat, int running, int when, int editNow)
{
    int idx;

    if (pat < 0)
        pat = MIA_PATTERNS - 1;
    if (pat >= MIA_PATTERNS)
        pat = 0;
    /* A running scene keeps the pattern on screen until the queue lands.
       Pattern keys still show the one you asked for right away. */
    if (!running || editNow)
        ch->editPat = (unsigned char)pat;
    if (!running) {
        idx = (int)(ch - a->song.ch);
        if ((int)ch->playPat != pat && idx >= 0 && idx < MIA_CHANNELS)
            mia_hold_tails(&a->engine, idx);
        ch->playPat = (unsigned char)pat;
        ch->nextPat = MIA_PAT_NONE;
        ch->nextWhen = 0;
        ch->patOrigin = 0;
    } else if (pat == (int)ch->playPat) {
        ch->nextPat = MIA_PAT_NONE;
        ch->nextWhen = 0;
    } else {
        ch->nextPat = (unsigned char)pat;
        ch->nextWhen = when ? 1 : 0;
    }
}

static void step_pattern(App *a, int dir, int when)
{
    MiaChannel *ch;
    char msg[64];

    ch = &a->song.ch[a->ch];
    queue_pattern(a, ch, (int)ch->editPat + dir, a->clock.running ? 1 : 0, when, 1);
    clamp_cursor(a);
    reveal(a);
    if (ch->nextPat < MIA_PATTERNS && ch->nextPat != ch->playPat) {
        if (when)
            snprintf(msg, sizeof msg, "Pattern %d on the next step", (int)ch->editPat + 1);
        else
            snprintf(msg, sizeof msg, "Pattern %d at the end of the pattern", (int)ch->editPat + 1);
    } else
        snprintf(msg, sizeof msg, "Pattern %d", (int)ch->editPat + 1);
    hint(a, msg);
}

static void store_scene_mix(App *a)
{
    int s;
    int c;

    s = a->scene;
    if (a->engine.mixWait)
        s = a->engine.mixScene;
    if (s < 0 || s >= MIA_SCENES)
        return;
    for (c = 0; c < MIA_CHANNELS; c++) {
        a->song.sceneMute[s][c] = a->song.ch[c].mute ? 1 : 0;
        a->song.sceneSolo[s][c] = a->song.ch[c].solo ? 1 : 0;
    }
}

static void load_scene_mix(App *a)
{
    int s;
    int c;

    s = a->scene;
    if (s < 0 || s >= MIA_SCENES)
        return;
    for (c = 0; c < MIA_CHANNELS; c++) {
        a->song.ch[c].mute = a->song.sceneMute[s][c] ? 1 : 0;
        a->song.ch[c].solo = a->song.sceneSolo[s][c] ? 1 : 0;
    }
}

/* The pattern window moved. Keep the cursor on the same screen line
   by pointing it at whatever pattern row is now under that line. */
static void hold_screen_cursor(App *a, int newTop)
{
    int screen;
    int oldRow;
    int n;

    if (newTop < 0)
        newTop = 0;
    screen = a->row - a->top;
    oldRow = a->row;
    a->top = newTop;
    if (!on_seq(a))
        return;
    n = edit_of(a)->length;
    if (n < 1)
        n = 1;
    if (n > MIA_MAX_ROWS)
        n = MIA_MAX_ROWS;
    a->row = newTop + screen;
    if (a->row < 0)
        a->row = 0;
    if (a->row >= n)
        a->row = n - 1;
    if (!a->visual)
        return;
    a->visRow += a->row - oldRow;
    if (a->visRow < 0)
        a->visRow = 0;
    if (a->visRow >= n)
        a->visRow = n - 1;
}

/* The scene that just became current plays from its first step.
   The clock jumps back to step 0 and keeps running. Jam Sync owns
   the clock, so that case only restarts the pattern row. */
static void scene_from_top(App *a)
{
    int c;
    unsigned long long now;
    unsigned long mb;

    a->engine.restartRows = 0;
    if (a->jamOn && a->extClock) {
        if (a->clock.running)
            a->engine.restartRows = 1;
        return;
    }
    now = app_now();
    jam_reanchor(&a->clock, 0, now);
    mb = jam_predict(&a->clock, now);
    for (c = 0; c < MIA_CHANNELS; c++) {
        a->song.ch[c].patOrigin = mia_step_of(mb, a->song.ch[c].divIndex);
        a->engine.voice[c].haveStep = 0;
        a->engine.voice[c].slideArm = -1;
    }
}

static void launch_scene_at(App *a, int s, int when)
{
    int c;
    int waiting;
    int cut;
    int live;
    char msg[80];

    if (s < 0)
        s = 0;
    if (s >= MIA_SCENES)
        s = MIA_SCENES - 1;
    /* While a scene is queued, the channels still hold the playing scene's mix. */
    if (!a->engine.mixWait)
        store_scene_mix(a);
    a->scene = s;
    a->song.curScene = (unsigned char)s;
    for (c = 0; c < MIA_CHANNELS && c < MIA_KITS; c++)
        a->song.ch[c].instrument = a->song.kit[s][c].instrument;
    /* < and > cut straight to the scene and show line 0. , and .
       still wait for the end of the pattern, which then starts at row 0. */
    cut = when != 0;
    live = a->clock.running ? 1 : 0;
    waiting = 0;
    for (c = 0; c < MIA_CHANNELS; c++) {
        queue_pattern(a, &a->song.ch[c], (int)a->song.scenePat[s][c],
            cut ? 0 : live, cut ? 0 : when, cut || !live);
        if (a->song.ch[c].nextPat < MIA_PATTERNS)
            waiting = 1;
    }
    if (a->clock.running && waiting) {
        a->engine.mixWait = 1;
        a->engine.mixWhen = when ? 1 : 0;
        a->engine.restartRows = 0;
    } else {
        load_scene_mix(a);
        a->engine.mixWait = 0;
        a->engine.mixScene = s;
        apply_scene_bpm(a);
        scene_from_top(a);
    }
    if (a->clock.running && waiting) {
        if (when)
            snprintf(msg, sizeof msg, "Scene %d on the next step, from the first step", s + 1);
        else
            snprintf(msg, sizeof msg, "Scene %d at the end of the pattern, from the first step", s + 1);
    }     else
        snprintf(msg, sizeof msg, "Scene %d from the first step", s + 1);
    hint(a, msg);
}

static void move_ins(App *a, int d)
{
    commit_digits(a);
    a->col += d;
    if (a->col < 0)
        a->col = INS_N - 1;
    if (a->col >= INS_N)
        a->col = 0;
}

static void nudge_ins(App *a, int small, int dir)
{
    MiaChannel *ch;
    int step;
    int v;
    int g;

    commit_digits(a);
    if (a->ch < 0)
        a->ch = 0;
    if (a->ch >= MIA_CHANNELS)
        a->ch = MIA_CHANNELS - 1;
    ch = &a->song.ch[a->ch];
    step = small ? dir : dir * 10;
    if (a->col == 0) {
        v = a->ch + dir;
        if (v < 0)
            v = MIA_CHANNELS - 1;
        if (v >= MIA_CHANNELS)
            v = 0;
        a->ch = v;
        return;
    }
    if (a->col == 1) {
        v = (int)ch->tune + (small ? dir : dir * 12);
        if (v < -48)
            v = -48;
        if (v > 48)
            v = 48;
        ch->tune = (signed char)v;
        return;
    }
    if (a->col == 2) {
        nudge_mix_pan(&ch->mixPan, step);
        return;
    }
    if (a->col == 3) {
        v = (int)ch->instFilt + dir;
        if (v < 0)
            v = 2;
        if (v > 2)
            v = 0;
        ch->instFilt = (unsigned char)v;
        return;
    }
    if (a->col == 4) {
        v = (int)ch->instCut;
        if (small)
            v += dir * 10;
        else if (dir > 0)
            v = (v < 1) ? 20 : v * 2;
        else
            v /= 2;
        if (v < 0)
            v = 0;
        if (v > 22050)
            v = 22050;
        ch->instCut = (unsigned short)v;
        if (ch->instFilt == 0)
            ch->instFilt = 1;
        return;
    }
    if (a->col == 5) {
        v = (int)ch->muteGroup + dir;
        if (v < 0)
            v = MIA_GROUPS;
        if (v > MIA_GROUPS)
            v = 0;
        ch->muteGroup = (unsigned char)v;
        return;
    }
    if (a->col == 6) {
        g = (int)ch->muteGroup;
        if (g < 1) {
            hint(a, "Set a mute group first");
            return;
        }
        v = (int)a->song.groupPoly[g - 1] + dir;
        if (v < 1)
            v = 1;
        if (v > MIA_CHANNELS)
            v = MIA_CHANNELS;
        a->song.groupPoly[g - 1] = (unsigned char)v;
        return;
    }
    if (a->col == 7) {
        v = (int)ch->scRole + dir;
        if (v < 0)
            v = MIA_SC_SLAVE;
        if (v > MIA_SC_SLAVE)
            v = MIA_SC_OFF;
        ch->scRole = (unsigned char)v;
        return;
    }
    if (a->col == 8) {
        v = (int)ch->scGroup + dir;
        if (v < 0)
            v = MIA_GROUPS;
        if (v > MIA_GROUPS)
            v = 0;
        ch->scGroup = (unsigned char)v;
        return;
    }
    if (a->col == 9) {
        v = (int)ch->scDepth + step;
        if (v < 0)
            v = 0;
        if (v > 255)
            v = 255;
        ch->scDepth = (unsigned char)v;
        return;
    }
    if (a->col == 10) {
        v = (int)ch->voices + dir;
        if (v < 1)
            v = 1;
        if (v > MIA_POLY)
            v = MIA_POLY;
        ch->voices = (unsigned char)v;
        return;
    }
    if (a->col == 11 || a->col == 12 || a->col == 14) {
        unsigned short *ms;

        ms = (a->col == 11) ? &ch->adsrA : (a->col == 12) ? &ch->adsrD : &ch->adsrR;
        v = (int)(*ms) + (small ? dir : dir * 50);
        if (v < 0)
            v = 0;
        if (v > (a->col == 14 ? MIA_REL_MAX_MS : 4000))
            v = (a->col == 14 ? MIA_REL_MAX_MS : 4000);
        *ms = (unsigned short)v;
        return;
    }
    if (a->col == 13) {
        v = (int)ch->adsrS + step;
        if (v < 0)
            v = 0;
        if (v > 255)
            v = 255;
        ch->adsrS = (unsigned char)v;
        return;
    }
    v = (int)ch->scDepth + step;
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    ch->scDepth = (unsigned char)v;
}

static void move_scene(App *a, int dRow, int dCol)
{
    commit_digits(a);
    a->row += dRow;
    a->col += dCol;
    clamp_cursor(a);
}

static void nudge_scene(App *a, int delta)
{
    int v;
    int t;

    commit_digits(a);
    if (a->row < 0 || a->row >= MIA_SCENES)
        return;
    if (a->col >= MIA_CHANNELS) {
        t = (int)(a->song.sceneTempo[a->row] / 100U) + delta;
        if (t < 20)
            t = 20;
        if (t > 400)
            t = 400;
        set_scene_bpm(a, a->row, (unsigned int)t * 100U);
        return;
    }
    if (a->col < 0)
        return;
    v = (int)a->song.scenePat[a->row][a->col] + delta;
    if (v < 0)
        v = 0;
    if (v >= MIA_PATTERNS)
        v = MIA_PATTERNS - 1;
    a->song.scenePat[a->row][a->col] = (unsigned char)v;
}

static int help_count(void);

static int range_lo(const App *a)
{
    int b;

    if (!a->visual)
        return a->row;
    b = a->visRow;
    if (b < a->row)
        return b;
    return a->row;
}

static int range_hi(const App *a)
{
    int b;

    if (!a->visual)
        return a->row;
    b = a->visRow;
    if (b > a->row)
        return b;
    return a->row;
}

static void copy_block(App *a)
{
    int lo;
    int hi;
    int i;
    int n;

    commit_digits(a);
    if (!on_seq(a)) {
        copy_line(a);
        return;
    }
    lo = range_lo(a);
    hi = range_hi(a);
    if (lo < 0)
        lo = 0;
    if (hi >= edit_of(a)->length)
        hi = edit_of(a)->length - 1;
    if (hi < lo)
        return;
    n = hi - lo + 1;
    if (n > MIA_MAX_ROWS)
        n = MIA_MAX_ROWS;
    for (i = 0; i < n; i++)
        a->block[i] = edit_of(a)->step[lo + i];
    a->blockN = n;
    a->haveBlock = 1;
    a->haveLine = 1;
    a->lineCopy = a->block[0];
    a->visual = 0;
    a->row = hi + 1;
    if (a->row >= edit_of(a)->length)
        a->row = edit_of(a)->length - 1;
    if (a->row < 0)
        a->row = 0;
    clamp_cursor(a);
    reveal(a);
    hint(a, n == 1 ? "Copied line" : "Copied lines");
}

static void paste_block(App *a)
{
    int i;
    int n;
    int len;

    commit_digits(a);
    if (!on_seq(a)) {
        paste_line(a);
        return;
    }
    if (!a->haveBlock) {
        hint(a, "No lines copied");
        return;
    }
    n = a->blockN;
    if (a->row < 0)
        a->row = 0;
    for (i = 0; i < n; i++) {
        int at;

        at = a->row + i;
        if (at >= MIA_MAX_ROWS)
            break;
        if (at >= edit_of(a)->length)
            edit_of(a)->length = (unsigned short)(at + 1);
        edit_of(a)->step[at] = a->block[i];
    }
    len = edit_of(a)->length;
    a->row = a->row + i;
    if (a->row >= len)
        a->row = len - 1;
    if (a->row < 0)
        a->row = 0;
    a->visual = 0;
    clamp_cursor(a);
    reveal(a);
    hint(a, "Pasted");
}

static void insert_below(App *a)
{
    MiaPattern *pat;
    int n;
    int row;

    if (!on_seq(a))
        return;
    commit_digits(a);
    pat = edit_of(a);
    n = pat->length;
    if (n < 1)
        n = 1;
    if (n >= MIA_MAX_ROWS) {
        hint(a, "Pattern is full");
        return;
    }
    row = a->row;
    if (row < 0)
        row = 0;
    if (row >= n)
        row = n - 1;
    if (row + 1 < n)
        memmove(&pat->step[row + 2], &pat->step[row + 1],
            (size_t)(n - row - 1) * sizeof(MiaStep));
    memset(&pat->step[row + 1], 0, sizeof(MiaStep));
    pat->length = (unsigned short)(n + 1);
    a->row = row + 1;
    clamp_cursor(a);
    reveal(a);
    hint(a, "Inserted");
}

static void clear_line(App *a)
{
    if (!on_seq(a))
        return;
    commit_digits(a);
    if (a->row < 0 || a->row >= edit_of(a)->length)
        return;
    memset(&edit_of(a)->step[a->row], 0, sizeof(MiaStep));
    hint(a, "Cleared");
}

static void clear_block(App *a)
{
    int lo;
    int hi;
    int i;

    if (!on_seq(a) || !a->visual)
        return;
    lo = range_lo(a);
    hi = range_hi(a);
    if (lo < 0)
        lo = 0;
    if (hi >= edit_of(a)->length)
        hi = edit_of(a)->length - 1;
    for (i = lo; i <= hi; i++)
        memset(&edit_of(a)->step[i], 0, sizeof(MiaStep));
    a->visual = 0;
    a->row = hi + 1;
    if (a->row >= edit_of(a)->length)
        a->row = edit_of(a)->length - 1;
    clamp_cursor(a);
    reveal(a);
    hint(a, "Cleared");
}

static void nudge_chain(App *a, int delta)
{
    MiaChainLine *line;
    MiaChannel *ch;
    int v;

    commit_digits(a);
    ch = &a->song.ch[a->ch];
    if (a->row < 0 || a->row >= MIA_CHAIN)
        return;
    line = &ch->chain[a->row];
    if (a->col == 0) {
        v = (int)line->pat + delta;
        if (v < 0)
            v = 0;
        if (v >= MIA_PATTERNS)
            v = MIA_PATTERNS - 1;
        line->pat = (unsigned char)v;
        if (line->times == 0)
            line->times = 1;
    } else {
        v = (int)line->times + delta;
        if (v < 0)
            v = 0;
        if (v > 64)
            v = 64;
        line->times = (unsigned char)v;
    }
    ch->chainRow = 0;
    ch->chainLeft = ch->chain[0].times;
}

static void nudge_kit_field(App *a, int small, int dir)
{
    MiaKit *kit;
    int v;
    int step;

    if (a->kit < 0 || a->kit >= MIA_KITS)
        a->kit = 0;
    kit = scene_kit(a, a->kit);
    kit->used = 1;
    if (kit->voices < 1)
        kit->voices = MIA_POLY;
    step = small ? dir : dir * 10;
    if (a->col == 0) {
        v = step_inst((int)kit->instrument, dir);
        kit->instrument = (unsigned char)v;
        return;
    }
    if (a->col == 1) {
        v = (int)kit->tune + (small ? dir : dir * 12);
        if (v < -48)
            v = -48;
        if (v > 48)
            v = 48;
        kit->tune = (signed char)v;
        return;
    }
    if (a->col == 2) {
        v = (int)kit->voices + dir;
        if (v < 1)
            v = 1;
        if (v > MIA_POLY)
            v = MIA_POLY;
        kit->voices = (unsigned char)v;
        return;
    }
    if (a->col == 3 || a->col == 4 || a->col == 6) {
        unsigned short *ms;

        ms = (a->col == 3) ? &kit->adsrA : (a->col == 4) ? &kit->adsrD : &kit->adsrR;
        v = (int)(*ms) + (small ? dir : dir * 50);
        if (v < 0)
            v = 0;
        if (v > (a->col == 6 ? MIA_REL_MAX_MS : 4000))
            v = (a->col == 6 ? MIA_REL_MAX_MS : 4000);
        *ms = (unsigned short)v;
        return;
    }
    v = (int)kit->adsrS + step;
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    kit->adsrS = (unsigned char)v;
}

static void bump_u16(unsigned short *v, int delta, int lo, int hi)
{
    int n;

    n = (int)(*v) + delta;
    if (n < lo)
        n = lo;
    if (n > hi)
        n = hi;
    *v = (unsigned short)n;
}

static MiaChannel *kit_channel(App *a)
{
    int i;

    i = a->kit;
    if (i < 0 || i >= MIA_CHANNELS)
        i = 0;
    return &a->song.ch[i];
}

/* Option edits the row under the cursor. j and l pick a column on an LFO or envelope. */
static void kit_nudge(App *a, int small, int dir)
{
    MiaKit *kit;
    MiaChannel *ch;
    int row;
    int step;

    if (a->kit < 0 || a->kit >= MIA_KITS)
        return;
    kit = scene_kit(a, a->kit);
    ch = kit_channel(a);
    kit->used = 1;
    row = a->kitRow;
    step = small ? dir : dir * 10;
    if (row < 0) {
        int k;

        k = a->kit + dir;
        if (k < 0)
            k = 0;
        if (k >= MIA_KITS)
            k = MIA_KITS - 1;
        a->kit = k;
        return;
    }
    if (row == 0) {
        int v;

        v = step_inst((int)kit->instrument, dir);
        kit->instrument = (unsigned char)v;
        if (a->kit < MIA_CHANNELS)
            a->song.ch[a->kit].instrument = kit->instrument;
    } else if (row == 1) {
        int u;

        u = unit_of((int)ch->mixVol) + (small ? dir : dir * 5);
        if (u < 0)
            u = 0;
        if (u > 100)
            u = 100;
        ch->mixVol = (unsigned char)byte_of_unit(u);
    } else if (row == 2) {
        int t;

        t = (int)kit->tune + (small ? dir : dir * 12);
        if (t < -48)
            t = -48;
        if (t > 48)
            t = 48;
        kit->tune = (signed char)t;
    } else if (row == 3) {
        nudge_mix_pan(&ch->mixPan, step);
    } else if (row == 4) {
        kit->filt = (unsigned char)((kit->filt + (dir > 0 ? 1 : 2)) % 3);
        ch->instFilt = kit->filt;
    } else if (row == 5) {
        int c;

        c = (int)kit->cut + (small ? dir : dir * 50);
        if (c < 0)
            c = 0;
        if (c > 22050)
            c = 22050;
        kit->cut = (unsigned short)c;
        ch->instCut = kit->cut;
    } else if (row == 6) {
        int g;

        g = (int)ch->muteGroup + dir;
        if (g < 0)
            g = 0;
        if (g > 8)
            g = 8;
        ch->muteGroup = (unsigned char)g;
    } else if (row == 7) {
        int g;

        g = (int)ch->muteGroup;
        if (g >= 1 && g <= 8) {
            int p;

            p = (int)a->song.groupPoly[g - 1] + dir;
            if (p < 1)
                p = 1;
            if (p > MIA_POLY)
                p = MIA_POLY;
            a->song.groupPoly[g - 1] = (unsigned char)p;
        }
    } else if (row == 8) {
        ch->scRole = (unsigned char)((ch->scRole + (dir > 0 ? 1 : 2)) % 3);
    } else if (row == 9) {
        int g;

        g = (int)ch->scGroup + dir;
        if (g < 0)
            g = 0;
        if (g > 8)
            g = 8;
        ch->scGroup = (unsigned char)g;
    } else if (row == 10) {
        int d;

        d = (int)ch->scDepth + step;
        if (d < 0)
            d = 0;
        if (d > 255)
            d = 255;
        ch->scDepth = (unsigned char)d;
    } else if (row == 11) {
        int v;

        v = (int)kit->voices + dir;
        if (v < 1)
            v = 1;
        if (v > MIA_POLY)
            v = MIA_POLY;
        kit->voices = (unsigned char)v;
    } else if (row == 12)
        bump_u16(&kit->adsrA, small ? dir : dir * 50, 0, 4000);
    else if (row == 13)
        bump_u16(&kit->adsrD, small ? dir : dir * 50, 0, 4000);
    else if (row == 14) {
        int s;

        s = (int)kit->adsrS + step;
        if (s < 0)
            s = 0;
        if (s > 255)
            s = 255;
        kit->adsrS = (unsigned char)s;
    }     else if (row == 15)
        bump_u16(&kit->adsrR, small ? dir : dir * 50, 0, MIA_REL_MAX_MS);
    else if (row == KIT_ROOT) {
        int n;

        n = (int)kit->wavRoot + (small ? dir : dir * 12);
        if (n < 1)
            n = 1;
        if (n > 127)
            n = 127;
        kit->wavRoot = (unsigned char)n;
    } else if (row == KIT_LOOP0 || row == KIT_LOOP1) {
        unsigned short *p;

        p = row == KIT_LOOP0 ? &kit->wavLoopLo : &kit->wavLoopHi;
        bump_u16(p, small ? dir : dir * 100, 0, 10000);
    }     else if (row == KIT_FADE)
        bump_u16(&kit->wavFade, small ? dir : dir * 50, 0, 1000);
    else if (row == KIT_CHO)
        kit->choOn = kit->choOn ? 0 : 1;
    else if (row == KIT_DLY)
        kit->dlyOn = kit->dlyOn ? 0 : 1;
    else if (row == KIT_DLY_MS)
        bump_u16(&kit->dlyMs, small ? dir : dir * 50, 2, 1000);
    else if (row == KIT_DLY_FB || row == KIT_DLY_MIX) {
        unsigned char *p;
        int n;

        p = row == KIT_DLY_FB ? &kit->dlyFb : &kit->dlyMix;
        n = (int)(*p) + (small ? dir : dir * 10);
        if (n < 0)
            n = 0;
        if (n > 255)
            n = 255;
        *p = (unsigned char)n;
    } else if (row == KIT_SHAPE) {
        int n;
        int last;

        last = mia_wt_count() - 1;
        if (last < 0)
            last = 0;
        n = (int)kit->wtIndex + (small ? dir : dir * 25);
        if (n < 0)
            n = 0;
        if (n > last)
            n = last;
        kit->wtIndex = (unsigned short)n;
    } else if (row >= KIT_DELAY && row <= KIT_WIDTH) {
        unsigned char *p;
        int n;

        p = &kit->choDelay;
        if (row == KIT_DEPTH)
            p = &kit->choDepth;
        else if (row == KIT_SPEED)
            p = &kit->choSpeed;
        else if (row == KIT_MIX)
            p = &kit->choMix;
        else if (row == KIT_FB)
            p = &kit->choFb;
        else if (row == KIT_WIDTH)
            p = &kit->choWidth;
        n = (int)(*p) + (small ? dir : dir * 10);
        if (n < 0)
            n = 0;
        if (n > 255)
            n = 255;
        *p = (unsigned char)n;
    } else if (row >= KIT_LFO0 && row < KIT_ENV0) {
        MiaLfo *lfo;
        static const int order[4] = {
            MIA_DEST_PITCH, MIA_DEST_VOL, MIA_DEST_PAN, MIA_DEST_CUT
        };
        int col;
        int cur;
        int i;

        lfo = &kit->lfo[row - KIT_LFO0];
        if (a->kit < MIA_CHANNELS)
            lfo->track = (unsigned char)a->kit;
        col = a->kitCol;
        if (col == 0)
            lfo->shape = (unsigned char)((lfo->shape + (dir > 0 ? 1 : 3)) & 3);
        else if (col == 1)
            lfo->mode = lfo->mode == MIA_LFO_MS ? MIA_LFO_BAR : MIA_LFO_MS;
        else if (col == 2) {
            if (lfo->mode == MIA_LFO_MS)
                bump_u16(&lfo->ms, small ? dir : dir * 50, 10, 10000);
            else
                lfo->barsQ = (unsigned short)neighbor_bars(lfo->barsQ, dir, !small);
        } else if (col == 3) {
            int d;

            d = (int)lfo->depth + step;
            if (d < 0)
                d = 0;
            if (d > 255)
                d = 255;
            lfo->depth = (unsigned char)d;
        } else {
            cur = 0;
            for (i = 0; i < 4; i++) {
                if (lfo->dest == order[i])
                    cur = i;
            }
            cur = (cur + (dir > 0 ? 1 : 3)) & 3;
            lfo->dest = (unsigned char)order[cur];
        }
    } else if (row >= KIT_ENV0 && row < KIT_ROWS) {
        MiaEnv *env;
        static const int order[6] = {
            MIA_DEST_VOL, MIA_DEST_PITCH, MIA_DEST_PAN, MIA_DEST_CUT,
            MIA_DEST_LFO, MIA_DEST_LFO_RATE
        };
        int ei;
        int col;
        int cur;
        int i;

        ei = row - KIT_ENV0;
        env = &kit->env[ei];
        if (a->kit < MIA_CHANNELS)
            env->track = (unsigned char)a->kit;
        col = a->kitCol;
        if (col == 0) {
            cur = 0;
            for (i = 0; i < 6; i++) {
                if (env->dest == order[i])
                    cur = i;
            }
            cur = (cur + (dir > 0 ? 1 : 5)) % 6;
            env->dest = (unsigned char)order[cur];
            if (!env_aims_lfo(env->dest) && a->kitCol > 5)
                a->kitCol = 0;
        } else if (col == 1) {
            int d;

            d = (int)env->depth + step;
            if (d < 0)
                d = 0;
            if (d > 255)
                d = 255;
            env->depth = (unsigned char)d;
        } else if (col == 2)
            bump_u16(&env->atkMs, small ? dir : dir * 50, 0, 4000);
        else if (col == 3)
            bump_u16(&env->decMs, small ? dir : dir * 50, 0, 4000);
        else if (col == 4) {
            int s;

            s = (int)env->susLvl + step;
            if (s < 0)
                s = 0;
            if (s > 255)
                s = 255;
            env->susLvl = (unsigned char)s;
        } else if (col == 5)
            bump_u16(&env->relMs, small ? dir : dir * 50, 0, 30000);
        else if (env_aims_lfo(env->dest)) {
            int w;

            w = (int)kit->envLfo[ei] + dir;
            if (w < 0)
                w = 0;
            if (w >= MIA_KIT_LFOS)
                w = MIA_KIT_LFOS - 1;
            kit->envLfo[ei] = (unsigned char)w;
        }
    }
}

/* i up, j left, k down, l right. The cluster sits under the right hand. */
static int nav_dir(int ch)
{
    if (ch >= 'A' && ch <= 'Z')
        ch = ch - 'A' + 'a';
    if (ch == 'i')
        return KEYIN_UP;
    if (ch == 'j')
        return KEYIN_LEFT;
    if (ch == 'k')
        return KEYIN_DOWN;
    if (ch == 'l')
        return KEYIN_RIGHT;
    return 0;
}

/*
 * Pages sit on a map. ctrl-j k l i and ctrl-arrows walk it.
 * On a pattern, option-i inserts a line.
 * k1    k2    k3    k4   k5 k6 k7 k8
 * tr1   tr2   tr3   tr4  tr5 tr6 tr7 tr8
 * scene, under whichever track you are on
 * chain, under scene
 * A kit cell is MAP_KIT plus the column. The kit holds the instrument, LFOs, and envelopes.
 * Settings opens with ~. It is not a cell on this map.
 */
#define MAP_ROWS 4
#define MAP_COLS 8
#define MAP_KIT 1000

static int track_col(const App *a)
{
    int c;

    c = a->ch;
    if (c < 0)
        c = 0;
    if (c >= MAP_COLS)
        c = MAP_COLS - 1;
    return c;
}

static int page_at(int row, int col)
{
    if (row < 0 || col < 0 || row >= MAP_ROWS || col >= MAP_COLS)
        return -1;
    if (row == 0)
        return MAP_KIT + col;
    if (row == 1)
        return col;
    if (row == 2)
        return PAGE_SCENE;
    return PAGE_CHAIN;
}

static int find_page(const App *a, int *row, int *col)
{
    int r;
    int c;

    if (a->page == PAGE_KIT) {
        c = a->kit;
        if (c < 0)
            c = 0;
        if (c >= MAP_COLS)
            c = MAP_COLS - 1;
        *row = 0;
        *col = c;
        return 1;
    }
    /* Scene sits under the track you left. Chain sits under scene. */
    if (a->page == PAGE_SCENE || a->page == PAGE_CHAIN) {
        *row = (a->page == PAGE_SCENE) ? 2 : 3;
        *col = track_col(a);
        return 1;
    }
    for (r = 0; r < MAP_ROWS; r++) {
        for (c = 0; c < MAP_COLS; c++) {
            if (page_at(r, c) == a->page) {
                *row = r;
                *col = c;
                return 1;
            }
        }
    }
    return 0;
}

static void open_cell(App *a, int cell)
{
    if (cell >= MAP_KIT && cell < MAP_KIT + MAP_COLS) {
        if (a->page != PAGE_KIT)
            goto_page(a, PAGE_KIT);
        a->kit = cell - MAP_KIT;
        return;
    }
    goto_page(a, cell);
}

static const char *map_name(int page)
{
    static const char *tr[8] = {"tr1", "tr2", "tr3", "tr4", "tr5", "tr6", "tr7", "tr8"};

    if (page < 0)
        return ".";
    if (page >= 0 && page < MIA_CHANNELS)
        return tr[page];
    if (page == PAGE_LFO)
        return "lfo";
    if (page == PAGE_JAM)
        return "jam";
    if (page == PAGE_MIX)
        return "mix";
    if (page == PAGE_HELP)
        return "help";
    if (page == PAGE_SET)
        return "set";
    if (page == PAGE_ENV)
        return "env";
    if (page == PAGE_INS)
        return "ins";
    if (page == PAGE_SCENE)
        return "scene";
    if (page >= MAP_KIT && page < MAP_KIT + MAP_COLS) {
        static const char *kitn[MAP_COLS] = {
            "k1", "k2", "k3", "k4", "k5", "k6", "k7", "k8"
        };
        return kitn[page - MAP_KIT];
    }
    if (page == PAGE_KIT)
        return "kit";
    if (page == PAGE_CHAIN)
        return "chain";
    if (page == PAGE_WAV)
        return "wav";
    return ".";
}

static void neighbor_pages(const App *a, int *up, int *down, int *left, int *right)
{
    int row;
    int col;

    *up = *down = *left = *right = -1;
    if (!find_page(a, &row, &col))
        return;
    *up = page_at(row - 1, col);
    *down = page_at(row + 1, col);
    if (a->page == PAGE_SCENE || a->page == PAGE_CHAIN)
        return;
    *left = page_at(row, col - 1);
    *right = page_at(row, col + 1);
}

static void move_page(App *a, int dir)
{
    int row;
    int col;
    int next;

    if ((a->page == PAGE_SCENE || a->page == PAGE_CHAIN)
            && (dir == KEYIN_LEFT || dir == KEYIN_RIGHT)) {
        hint(a, "Edge of the map");
        return;
    }
    if (!find_page(a, &row, &col)) {
        int saved;

        saved = a->page;
        if (a->backPage < 0)
            return;
        a->page = a->backPage;
        if (!find_page(a, &row, &col)) {
            a->page = saved;
            return;
        }
        a->page = saved;
    }
    if (dir == KEYIN_UP)
        row--;
    else if (dir == KEYIN_DOWN)
        row++;
    else if (dir == KEYIN_LEFT)
        col--;
    else if (dir == KEYIN_RIGHT)
        col++;
    next = page_at(row, col);
    if (next < 0) {
        hint(a, "Edge of the map");
        return;
    }
    open_cell(a, next);
}

/* Ctrl-digit. Shift used to open pages. It types now. */
static int bank_page(int digit)
{
    static const int ctrlb[10] = {
        PAGE_CHAIN, 0, 1, 2, 3, 4, 5, 6, 7, PAGE_SCENE
    };

    if (digit < 0 || digit > 9)
        return -1;
    return ctrlb[digit];
}

/* Shift-digits type on a number. On a note they open a page instead. */
static int typing_digits(const App *a)
{
    if (a->knob == 3 || a->knob == 4)
        return 1;
    if (a->knob >= 0)
        return 0;
    if (on_seq(a) && is_note_col(a->col)) {
        if (a->col == 0 && a->song.ch[a->ch].hzMode
                && a->song.ch[a->ch].instrument != MIA_NOISE)
            return 1;
        return 0;
    }
    if (on_seq(a) || on_ins(a) || on_scene(a) || on_kit(a) || on_chain(a)
            || on_mix(a) || on_env(a) || on_lfo(a) || on_wav(a))
        return 1;
    return 0;
}

static int piano_pc(int ch)
{
    if (ch >= 'A' && ch <= 'Z')
        ch = ch - 'A' + 'a';
    if (ch == 'a')
        return 0;
    if (ch == 'w')
        return 1;
    if (ch == 's')
        return 2;
    if (ch == 'e')
        return 3;
    if (ch == 'd')
        return 4;
    if (ch == 'f')
        return 5;
    if (ch == 't')
        return 6;
    if (ch == 'g')
        return 7;
    if (ch == 'y')
        return 8;
    if (ch == 'h')
        return 9;
    if (ch == 'u')
        return 10;
    if (ch == 'j')
        return 11;
    return -1;
}

static void play_piano(App *a, int pc)
{
    int note;
    int ch;

    note = (int)make_note(pc, a->keyOct);
    ch = a->ch;
    if (on_kit(a) && a->kit >= 0 && a->kit < MIA_CHANNELS)
        ch = a->kit;
    if (ch < 0 || ch >= MIA_CHANNELS)
        ch = 0;
    mia_preview(&a->engine, ch, (unsigned char)note);
}

#define HIST_MAX 100

typedef struct {
    MiaSong song;
} Snap;

static void keep_sample(void **seen, int *n, int cap, void *p)
{
    int j;

    if (p == 0 || *n >= cap)
        return;
    for (j = 0; j < *n; j++) {
        if (seen[j] == p)
            return;
    }
    seen[(*n)++] = p;
    free(p);
}

static void release_samples(MiaSong *s)
{
    void **seen;
    int cap;
    int n;
    int i;
    int z;
    int sc;

    cap = (MIA_CHANNELS + MIA_SCENES * MIA_KITS) * (1 + MIA_ZONES);
    seen = (void **)malloc((size_t)cap * sizeof(void *));
    if (seen == 0)
        return;
    n = 0;
    for (i = 0; i < MIA_CHANNELS; i++) {
        keep_sample(seen, &n, cap, (void *)s->ch[i].sample);
        s->ch[i].sample = 0;
        for (z = 0; z < MIA_ZONES; z++) {
            keep_sample(seen, &n, cap, (void *)s->ch[i].zone[z].sample);
            s->ch[i].zone[z].sample = 0;
        }
    }
    for (sc = 0; sc < MIA_SCENES; sc++) {
        for (i = 0; i < MIA_KITS; i++) {
            keep_sample(seen, &n, cap, (void *)s->kit[sc][i].sample);
            s->kit[sc][i].sample = 0;
            for (z = 0; z < MIA_ZONES; z++) {
                keep_sample(seen, &n, cap, (void *)s->kit[sc][i].zone[z].sample);
                s->kit[sc][i].zone[z].sample = 0;
            }
        }
    }
    free(seen);
}

static short *dup_pcm(const short *src, unsigned long frames, int chans)
{
    short *p;
    unsigned long n;

    if (src == 0 || frames == 0)
        return 0;
    if (chans < 2)
        chans = 1;
    n = frames * (unsigned long)chans;
    p = (short *)malloc(n * sizeof(short));
    if (p == 0)
        return 0;
    memcpy(p, src, n * sizeof(short));
    return p;
}

static void own_pcm(const short **slot, unsigned long *frames, unsigned char *chans)
{
    const short *src;
    short *copy;

    src = *slot;
    copy = dup_pcm(src, *frames, (int)*chans);
    *slot = copy;
    if (src != 0 && copy == 0) {
        *frames = 0;
        *chans = 0;
    }
}

/* Scenes that still share one buffer keep sharing it in the snapshot.
   A scene that loaded its own file gets its own copy. */
static void own_mapped(const short **from, short **to, int *n, int cap,
    const short **slot, unsigned long *frames, unsigned char *chans)
{
    const short *src;
    int i;
    short *copy;

    src = *slot;
    if (src == 0 || frames == 0 || *frames == 0) {
        *slot = 0;
        return;
    }
    for (i = 0; i < *n; i++) {
        if (from[i] == src) {
            *slot = to[i];
            return;
        }
    }
    copy = dup_pcm(src, *frames, (int)*chans);
    *slot = copy;
    if (copy == 0) {
        *frames = 0;
        *chans = 0;
        return;
    }
    if (*n < cap) {
        from[*n] = src;
        to[*n] = copy;
        *n += 1;
    }
}

/* The snapshot shares the song's sample pointers until this runs.
   Call it off the audio lock. Copying a long sample there is a dropout. */
static void snap_own_samples(Snap *s)
{
    const short **from;
    short **to;
    int cap;
    int n;
    int i;
    int z;
    int sc;

    if (s == 0)
        return;
    cap = (MIA_CHANNELS + MIA_SCENES * MIA_KITS) * (1 + MIA_ZONES);
    from = (const short **)malloc((size_t)cap * sizeof(const short *));
    to = (short **)malloc((size_t)cap * sizeof(short *));
    if (from == 0 || to == 0) {
        free(from);
        free(to);
        return;
    }
    n = 0;
    for (i = 0; i < MIA_CHANNELS; i++)
        own_mapped(from, to, &n, cap, &s->song.ch[i].sample,
            &s->song.ch[i].sampleFrames, &s->song.ch[i].sampleCh);
    for (sc = 0; sc < MIA_SCENES; sc++) {
        for (i = 0; i < MIA_KITS; i++)
            own_mapped(from, to, &n, cap, &s->song.kit[sc][i].sample,
                &s->song.kit[sc][i].sampleFrames, &s->song.kit[sc][i].sampleCh);
    }
    for (i = 0; i < MIA_CHANNELS; i++) {
        for (z = 0; z < MIA_ZONES; z++)
            own_mapped(from, to, &n, cap, &s->song.ch[i].zone[z].sample,
                &s->song.ch[i].zone[z].sampleFrames, &s->song.ch[i].zone[z].sampleCh);
    }
    for (sc = 0; sc < MIA_SCENES; sc++) {
        for (i = 0; i < MIA_KITS; i++) {
            for (z = 0; z < MIA_ZONES; z++)
                own_mapped(from, to, &n, cap, &s->song.kit[sc][i].zone[z].sample,
                    &s->song.kit[sc][i].zone[z].sampleFrames,
                    &s->song.kit[sc][i].zone[z].sampleCh);
        }
    }
    free(from);
    free(to);
}

static Snap *snap_shallow(const MiaSong *song)
{
    Snap *s;

    s = (Snap *)malloc(sizeof *s);
    if (s == 0)
        return 0;
    s->song = *song;
    return s;
}

static Snap *snap_take(const MiaSong *song)
{
    Snap *s;

    s = snap_shallow(song);
    if (s != 0)
        snap_own_samples(s);
    return s;
}

static void snap_free(Snap *s)
{
    if (s == 0)
        return;
    release_samples(&s->song);
    free(s);
}

static void hist_clear(void **stack, int *n)
{
    int i;

    for (i = 0; i < *n; i++)
        snap_free((Snap *)stack[i]);
    *n = 0;
}

static void hist_push(void **stack, int *n, Snap *s)
{
    if (s == 0)
        return;
    if (*n >= HIST_MAX) {
        snap_free((Snap *)stack[0]);
        memmove(stack, stack + 1, (size_t)(HIST_MAX - 1) * sizeof stack[0]);
        *n = HIST_MAX - 1;
    }
    stack[(*n)++] = s;
}

static void hist_undo(App *a)
{
    Snap *prev;
    Snap *now;

    if (a->undoN < 1) {
        hint(a, "Nothing to undo");
        return;
    }
    now = snap_take(&a->song);
    prev = (Snap *)a->undoHist[--a->undoN];
    a->undoHist[a->undoN] = 0;
    release_samples(&a->song);
    a->song = prev->song;
    free(prev);
    hist_push(a->redoHist, &a->redoN, now);
    hint(a, "Undo");
}

static void hist_redo(App *a)
{
    Snap *next;
    Snap *now;

    if (a->redoN < 1) {
        hint(a, "Nothing to redo");
        return;
    }
    now = snap_take(&a->song);
    next = (Snap *)a->redoHist[--a->redoN];
    a->redoHist[a->redoN] = 0;
    release_samples(&a->song);
    a->song = next->song;
    free(next);
    hist_push(a->undoHist, &a->undoN, now);
    hint(a, "Redo");
}

static int shift_span(const App *a)
{
    if (on_seq(a) && a->col == 0 && a->song.ch[a->ch].hzMode
            && a->song.ch[a->ch].instrument != MIA_NOISE)
        return 100;
    if (note_octave_step(a))
        return 12;
    return 10;
}

static void nudge_shift(App *a, int ch)
{
    int lower;
    int dir;
    int big;
    int step;

    lower = ch;
    if (lower >= 'A' && lower <= 'Z')
        lower = lower - 'A' + 'a';
    big = (lower == 'i' || lower == 'o');
    if (lower == 'k' || lower == 'i')
        dir = -1;
    else if (lower == 'l' || lower == 'o')
        dir = 1;
    else
        return;
    step = big ? shift_span(a) : 1;
    if (on_seq(a))
        nudge_cell(a, dir * step);
    else if (on_ins(a))
        nudge_ins(a, big ? 0 : 1, dir);
    else if (on_chain(a))
        nudge_chain(a, dir * step);
    else if (on_kit(a))
        kit_nudge(a, big ? 0 : 1, dir);
    else if (on_scene(a))
        nudge_scene(a, dir * (big ? 10 : 1));
    else if (on_env(a))
        cycle_env(a, dir * step);
    else if (on_lfo(a))
        cycle_lfo(a, dir * step);
    else if (on_wav(a))
        wav_nudge(a, dir * (big ? 10 : 1));
}

static void edit_arrow(App *a, int kind)
{
    int dir;
    int step;
    int big;

    big = (kind == KEYIN_LEFT || kind == KEYIN_RIGHT);
    dir = (kind == KEYIN_UP || kind == KEYIN_RIGHT) ? 1 : -1;
    if (!big)
        step = 1;
    else if (on_seq(a) && a->col == 0 && a->song.ch[a->ch].hzMode
            && a->song.ch[a->ch].instrument != MIA_NOISE)
        step = 100;
    else if (a->col == COL_AK || a->col == COL_SU || a->col == COL_DU)
        step = 50;
    else if (note_octave_step(a))
        step = 12;
    else
        step = 10;
    nudge_cell(a, dir * step);
}

static void edit_open_value(App *a, int kind)
{
    int big;
    int dir;

    big = (kind == KEYIN_LEFT || kind == KEYIN_RIGHT);
    dir = (kind == KEYIN_UP || kind == KEYIN_RIGHT) ? 1 : -1;
    if (a->knob >= 0)
        nudge_knob(a, big ? 0 : 1, dir);
    else if (on_kit(a))
        kit_nudge(a, big ? 0 : 1, dir);
    else
        edit_arrow(a, kind);
}

static void write_step_note(App *a, int pc)
{
    if (pc >= 0)
        play_piano(a, pc);
    put_note(a, pc < 0 ? (unsigned char)MIA_NOTE_REST : make_note(pc, a->keyOct));
    move_row(a, 1);
    a->field = 1;
}

static void cursor_edge(App *a, int bottom)
{
    commit_digits(a);
    a->knob = -1;
    if (on_lfo(a))
        a->lfo = bottom ? MIA_LFOS - 1 : 0;
    else if (on_env(a))
        a->env = bottom ? MIA_ENVS - 1 : 0;
    else if (on_kit(a))
        a->kitRow = bottom ? KIT_ROWS - 1 : -1;
    else if (on_scene(a))
        a->row = bottom ? MIA_SCENES - 1 : 0;
    else if (on_chain(a))
        a->row = bottom ? MIA_CHAIN - 1 : 0;
    else if (on_help(a)) {
        int n;

        n = help_count();
        a->helpTop = bottom ? n - 1 : 0;
        if (a->helpTop < 0)
            a->helpTop = 0;
    } else if (on_wav(a))
        a->row = bottom ? 3 : 0;
    else {
        int n;

        n = edit_of(a)->length;
        if (n < 1)
            n = 1;
        a->row = bottom ? n - 1 : 0;
    }
    clamp_cursor(a);
    reveal(a);
}

static int loop_here(const App *a)
{
    const MiaChannel *ch;

    if (!on_seq(a) || a->ch < 0 || a->ch >= MIA_CHANNELS)
        return 0;
    ch = &a->song.ch[a->ch];
    return ch->loopOn && (int)ch->loopPat == (int)ch->editPat;
}

static void clear_loop(App *a)
{
    if (!loop_here(a))
        return;
    a->song.ch[a->ch].loopOn = 0;
    hint(a, "Loop cleared");
}

static void toggle_loop(App *a)
{
    MiaChannel *ch;
    int lo;
    int hi;
    int n;

    if (!on_seq(a) || !a->visual)
        return;
    ch = &a->song.ch[a->ch];
    n = (int)edit_of(a)->length;
    if (n < 1)
        n = 1;
    lo = range_lo(a);
    hi = range_hi(a);
    a->visual = 0;
    if (lo < 0)
        lo = 0;
    if (hi >= n)
        hi = n - 1;
    if (lo > hi) {
        int t;

        t = lo;
        lo = hi;
        hi = t;
    }
    ch->loopOn = 1;
    ch->loopPat = ch->editPat;
    ch->loopLo = (unsigned short)lo;
    ch->loopHi = (unsigned short)hi;
    hint(a, "Loop set");
}

static void clear_pattern(App *a)
{
    MiaPattern *pat;
    MiaChannel *ch;
    int i;

    if (a->ch < 0 || a->ch >= MIA_CHANNELS)
        return;
    ch = &a->song.ch[a->ch];
    pat = &ch->pat[ch->editPat < MIA_PATTERNS ? ch->editPat : 0];
    for (i = 0; i < MIA_MAX_ROWS; i++)
        memset(&pat->step[i], 0, sizeof(MiaStep));
    pat->length = 8;
    if (ch->loopOn && ch->loopPat == ch->editPat)
        ch->loopOn = 0;
    a->row = 0;
    a->col = 0;
    a->visual = 0;
    a->digits = -1;
    a->digitN = 0;
    clamp_cursor(a);
    reveal(a);
    hint(a, "Pattern cleared");
}

static void new_project(App *a)
{
    release_samples(&a->song);
    free(a->hearPcm);
    a->hearPcm = 0;
    a->hearFrames = 0;
    a->engine.hear = 0;
    hist_clear(a->undoHist, &a->undoN);
    hist_clear(a->redoHist, &a->redoN);
    mia_song_init(&a->song);
    mia_engine_init(&a->engine, &a->song, a->noise);
    jam_init(&a->clock, 1);
    jam_set_tempo(&a->clock, a->song.tempo, app_now());
    jam_reanchor(&a->clock, 0, app_now());
    a->page = 0;
    a->ch = 0;
    a->row = 0;
    a->col = 0;
    a->knob = -1;
    a->digits = -1;
    a->digitN = 0;
    a->visual = 0;
    a->playKeys = 0;
    a->field = 0;
    a->top = 0;
    a->jamOn = 0;
    a->keyOct = 4;
    a->haveBlock = 0;
    a->haveLine = 0;
    a->haveCell = 0;
    a->pick.on = 0;
    a->wtOn = 0;
    a->projName[0] = 0;
    a->wavPct = -1;
    a->askNew = 0;
    default_folder(a->projDir, sizeof a->projDir);
    default_folder(a->wavDir, sizeof a->wavDir);
    snprintf(a->wavName, sizeof a->wavName, "wav-export.wav");
    hint(a, "New project");
}

static int shift_edit_key(int ch)
{
    if (ch >= 'A' && ch <= 'Z')
        ch = ch - 'A' + 'a';
    return ch == 'k' || ch == 'l' || ch == 'i' || ch == 'o';
}

static int wt_hit(const char *name, const char *find)
{
    int i;
    int j;

    if (find == 0 || find[0] == 0)
        return 1;
    for (i = 0; name[i] != 0; i++) {
        for (j = 0; find[j] != 0; j++) {
            int a;
            int b;

            a = name[i + j];
            b = find[j];
            if (a >= 'A' && a <= 'Z')
                a = a - 'A' + 'a';
            if (b >= 'A' && b <= 'Z')
                b = b - 'A' + 'a';
            if (a == 0 || a != b)
                break;
        }
        if (find[j] == 0)
            return 1;
    }
    return 0;
}

static int wt_match_count(const App *a)
{
    int i;
    int n;
    int c;

    n = mia_wt_count();
    c = 0;
    for (i = 0; i < n; i++) {
        if (wt_hit(mia_wt_name(i), a->wtFind))
            c++;
    }
    return c;
}

static int wt_nth(const App *a, int nth)
{
    int i;
    int n;
    int c;

    n = mia_wt_count();
    c = 0;
    for (i = 0; i < n; i++) {
        if (!wt_hit(mia_wt_name(i), a->wtFind))
            continue;
        if (c == nth)
            return i;
        c++;
    }
    return 0;
}

static MiaKit *wt_kit(App *a)
{
    int i;

    i = a->kit;
    if (i < 0 || i >= MIA_KITS)
        i = a->ch;
    if (i < 0 || i >= MIA_KITS)
        i = 0;
    return scene_kit(a, i);
}

static void wt_hear(App *a)
{
    int n;
    int idx;

    n = wt_match_count(a);
    if (n < 1)
        return;
    if (a->wtSel < 0)
        a->wtSel = 0;
    if (a->wtSel >= n)
        a->wtSel = n - 1;
    idx = wt_nth(a, a->wtSel);
    wt_kit(a)->wtIndex = (unsigned short)idx;
}

static void wt_open(App *a)
{
    MiaKit *kit;

    kit = wt_kit(a);
    a->wtOn = 1;
    a->wtRow = 7;
    a->wtField = 0;
    a->wtFind[0] = 0;
    a->digits = -1;
    a->digitN = 0;
    a->field = 0;
    a->wtSel = (int)kit->wtIndex;
    if (a->wtSel < 0 || a->wtSel >= mia_wt_count())
        a->wtSel = 0;
    a->wtTop = a->wtSel - 8;
    if (a->wtTop < 0)
        a->wtTop = 0;
}

static void wt_nudge_knob(App *a, int delta)
{
    MiaKit *kit;
    unsigned char *p;
    int v;

    kit = wt_kit(a);
    if (a->wtRow == 0)
        p = &kit->choDelay;
    else if (a->wtRow == 1)
        p = &kit->choDepth;
    else if (a->wtRow == 2)
        p = &kit->choSpeed;
    else if (a->wtRow == 3)
        p = &kit->choMix;
    else if (a->wtRow == 4)
        p = &kit->choFb;
    else
        p = &kit->choWidth;
    v = (int)(*p) + delta;
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    *p = (unsigned char)v;
    a->digits = v;
    a->digitN = 1;
}

static void wt_type_find(App *a, int ch)
{
    int n;

    if (ch >= 'A' && ch <= 'Z')
        ch = ch - 'A' + 'a';
    n = (int)strlen(a->wtFind);
    if (n + 1 >= (int)sizeof a->wtFind)
        return;
    a->wtFind[n] = (char)ch;
    a->wtFind[n + 1] = 0;
    a->wtSel = 0;
    a->wtTop = 0;
    a->wtRow = 7;
    wt_hear(a);
}

static void wt_back_find(App *a)
{
    int n;

    n = (int)strlen(a->wtFind);
    if (n > 0)
        a->wtFind[n - 1] = 0;
    a->wtSel = 0;
    a->wtTop = 0;
    wt_hear(a);
}

static void wt_key(App *a, const KeyIn *key)
{
    KeyIn local;
    int ch;
    int text;
    int num;
    int step;
    int n;

    local = *key;
    ch = (local.kind == KEYIN_CHAR) ? local.ch : -1;
    text = a->wtField && a->wtRow == 6;
    num = a->wtField && a->wtRow >= 0 && a->wtRow < 6;
    if (!text && !local.ctrl && !local.meta && local.kind == KEYIN_CHAR) {
        int dir;

        dir = nav_dir(ch);
        if (dir != 0)
            local.kind = dir;
    }
    if (local.kind == KEYIN_ESCAPE) {
        if (a->wtField) {
            a->wtField = 0;
            a->digits = -1;
            a->digitN = 0;
            return;
        }
        a->wtOn = 0;
        return;
    }
    if (text && local.kind == KEYIN_DELETE) {
        wt_back_find(a);
        return;
    }
    if (text && local.kind == KEYIN_CHAR && ch >= 32 && ch < 127) {
        wt_type_find(a, ch);
        return;
    }
    if (num && local.kind == KEYIN_CHAR && ch >= '0' && ch <= '9') {
        int v;

        if (a->digits < 0 || a->digitN <= 0)
            v = ch - '0';
        else
            v = a->digits * 10 + (ch - '0');
        a->digitN++;
        if (v > 255) {
            v = ch - '0';
            a->digitN = 1;
        }
        a->digits = v;
        if (a->wtRow == 0)
            wt_kit(a)->choDelay = (unsigned char)v;
        else if (a->wtRow == 1)
            wt_kit(a)->choDepth = (unsigned char)v;
        else if (a->wtRow == 2)
            wt_kit(a)->choSpeed = (unsigned char)v;
        else if (a->wtRow == 3)
            wt_kit(a)->choMix = (unsigned char)v;
        else if (a->wtRow == 4)
            wt_kit(a)->choFb = (unsigned char)v;
        else
            wt_kit(a)->choWidth = (unsigned char)v;
        return;
    }
    if (num && (local.kind == KEYIN_UP || local.kind == KEYIN_DOWN
            || local.kind == KEYIN_LEFT || local.kind == KEYIN_RIGHT)) {
        int dir;
        int big;

        dir = (local.kind == KEYIN_UP || local.kind == KEYIN_RIGHT) ? 1 : -1;
        big = (local.kind == KEYIN_LEFT || local.kind == KEYIN_RIGHT);
        wt_nudge_knob(a, big || local.shift ? dir * 10 : dir);
        return;
    }
    if (local.kind == KEYIN_RETURN) {
        if (a->wtRow < 7) {
            a->wtField = a->wtField ? 0 : 1;
            a->digits = -1;
            a->digitN = 0;
            return;
        }
        wt_hear(a);
        a->wtOn = 0;
        hint(a, mia_wt_name(wt_kit(a)->wtIndex));
        return;
    }
    if (local.kind == KEYIN_DELETE) {
        wt_back_find(a);
        return;
    }
    if (!text && local.kind == KEYIN_CHAR && ch >= 32 && ch < 127
            && ch != 'i' && ch != 'I' && ch != 'j' && ch != 'J'
            && ch != 'k' && ch != 'K' && ch != 'l' && ch != 'L') {
        wt_type_find(a, ch);
        return;
    }
    n = wt_match_count(a);
    step = local.shift ? 10 : 1;
    if (local.kind == KEYIN_LEFT || local.kind == KEYIN_RIGHT)
        step = local.shift ? 10 : 25;
    if (local.kind == KEYIN_UP || local.kind == KEYIN_LEFT) {
        if (a->wtRow >= 7) {
            a->wtSel -= step;
            if (a->wtSel < 0) {
                a->wtSel = 0;
                if (local.kind == KEYIN_UP)
                    a->wtRow = 6;
            }
            wt_hear(a);
        } else if (a->wtRow > 0) {
            a->wtField = 0;
            a->wtRow--;
        }
        return;
    }
    if (local.kind == KEYIN_DOWN || local.kind == KEYIN_RIGHT) {
        if (a->wtRow < 7) {
            a->wtField = 0;
            a->wtRow++;
            if (a->wtRow >= 7)
                wt_hear(a);
        } else if (n > 0) {
            a->wtSel += step;
            if (a->wtSel >= n)
                a->wtSel = n - 1;
            wt_hear(a);
        }
        return;
    }
}

static void draw_wt(App *a, Screen *s, int y0, int height)
{
    MiaKit *kit;
    char line[80];
    int matches;
    int y;
    int listH;
    int i;
    int shown;
    const char *labels[7];
    int values[6];

    kit = wt_kit(a);
    matches = wt_match_count(a);
    if (matches > 0 && a->wtSel >= matches)
        a->wtSel = matches - 1;
    if (a->wtSel < 0)
        a->wtSel = 0;
    snprintf(line, sizeof line, "cycles   %d", matches);
    put_str(s, 0, y0, line, -1, 0);
    labels[0] = "delay";
    labels[1] = "depth";
    labels[2] = "speed";
    labels[3] = "mix";
    labels[4] = "feedback";
    labels[5] = "width";
    labels[6] = "find";
    values[0] = (int)kit->choDelay;
    values[1] = (int)kit->choDepth;
    values[2] = (int)kit->choSpeed;
    values[3] = (int)kit->choMix;
    values[4] = (int)kit->choFb;
    values[5] = (int)kit->choWidth;
    y = y0 + 1;
    for (i = 0; i < 7 && (y - y0) < height; i++) {
        int on;

        if (i < 6) {
            if (a->wtField && a->wtRow == i && a->digits >= 0)
                snprintf(line, sizeof line, "%-12s%d", labels[i], a->digits);
            else
                snprintf(line, sizeof line, "%-12s%d", labels[i], values[i]);
        } else
            snprintf(line, sizeof line, "%-12s%s", labels[i], a->wtFind);
        on = a->wtRow == i;
        put_str(s, 0, y, line, on ? 12 : -1, on ? (int)strlen(line) - 12 : 0);
        y++;
    }
    listH = height - (y - y0);
    if (listH < 1)
        listH = 1;
    if (a->wtRow >= 7) {
        if (a->wtSel < a->wtTop)
            a->wtTop = a->wtSel;
        if (a->wtSel >= a->wtTop + listH)
            a->wtTop = a->wtSel - listH + 1;
    }
    if (a->wtTop < 0)
        a->wtTop = 0;
    for (i = 0; i < listH && (y - y0) < height; i++) {
        int nth;
        int on;
        const char *name;

        nth = a->wtTop + i;
        if (nth >= matches)
            break;
        name = mia_wt_name(wt_nth(a, nth));
        snprintf(line, sizeof line, "%s", name);
        on = a->wtRow >= 7 && nth == a->wtSel;
        shown = (int)strlen(line);
        if (shown > 40)
            shown = 40;
        put_str(s, 0, y, line, on ? 0 : -1, on ? shown : 0);
        y++;
    }
}

static void dispatch(App *a, const KeyIn *k)
{
    int ch;
    int page;
    int shift;
    KeyIn moved;

    ch = (k->kind == KEYIN_CHAR) ? k->ch : -1;
    shift = k->shift;
    if (a->askNew) {
        a->askNew = 0;
        if (k->kind == KEYIN_CHAR && k->ctrl && !k->meta && (ch == 'q' || ch == 'Q')) {
            a->quit = 1;
            return;
        }
        if (k->kind == KEYIN_CHAR && !k->ctrl && !k->meta && (ch == 'y' || ch == 'Y'))
            new_project(a);
        return;
    }
    if (k->kind == KEYIN_CHAR && k->ctrl && !k->meta && (ch == 'n' || ch == 'N')) {
        a->askNew = 1;
        return;
    }
    if (a->wtOn && !(k->kind == KEYIN_CHAR && k->ctrl && ch == 'q')) {
        wt_key(a, k);
        return;
    }
    if (k->kind == KEYIN_CHAR && k->ctrl && !k->meta) {
        int dir;

        if (ch == 'q') {
            a->quit = 1;
            return;
        }
        if (ch == 'o') {
            picker_start(a, PICK_OPEN);
            return;
        }
        if (ch == 's') {
            if (a->pick.on && a->pick.mode == PICK_SAVE) {
                save_current(a);
                return;
            }
            picker_start(a, PICK_SAVE);
            return;
        }
        if (ch == 'e') {
            if (on_wav(a))
                export_wav(a);
            else
                goto_page(a, PAGE_WAV);
            return;
        }
        if (!a->pick.on && (ch == 'a' || ch == 'A') && on_seq(a)) {
            int n;

            commit_digits(a);
            n = edit_of(a)->length;
            if (n < 1)
                n = 1;
            if (n > MIA_MAX_ROWS)
                n = MIA_MAX_ROWS;
            a->visual = 1;
            a->visRow = 0;
            a->row = n - 1;
            clamp_cursor(a);
            reveal(a);
            hint(a, "All rows");
            return;
        }
        if (!a->pick.on && shift && (ch == 'c' || ch == 'v')) {
            if (ch == 'c')
                copy_cell(a);
            else
                paste_cell(a);
            return;
        }
        if (!a->pick.on && ch == 'c') {
            if (on_seq(a) && a->visual)
                copy_block(a);
            else {
                a->haveBlock = 0;
                copy_line(a);
            }
            return;
        }
        if (!a->pick.on && ch == 'v') {
            if (a->haveBlock)
                paste_block(a);
            else
                paste_line(a);
            return;
        }
        if (!a->pick.on && !on_wav(a) && !on_help(a) && (dir = nav_dir(ch)) != 0) {
            move_page(a, dir);
            return;
        }
        if (!a->pick.on && !on_wav(a) && !on_help(a) && !shift && ch >= '0' && ch <= '9') {
            goto_page(a, bank_page(ch - '0'));
            return;
        }
    }
    if (!a->pick.on && on_wav(a) && a->field) {
        KeyIn editing;

        editing = *k;
        if (editing.kind == KEYIN_CHAR && !editing.ctrl && !editing.meta
                && a->row != 4) {
            int dir;

            dir = nav_dir(editing.ch);
            if (dir != 0)
                editing.kind = dir;
        }
        wav_key(a, &editing);
        return;
    }
    if (!a->pick.on && k->meta && !k->ctrl && !shift && (ch == 'c' || ch == 'C')) {
        clear_pattern(a);
        return;
    }
    if (!a->pick.on && k->meta && !k->ctrl && !shift && (ch == 'i' || ch == 'I') && on_seq(a)) {
        a->field = 0;
        insert_below(a);
        return;
    }
    if (!a->pick.on && (on_ins(a) || on_kit(a))
            && k->kind == KEYIN_CHAR && !k->ctrl && !k->meta
            && (ch == 'a' || ch == 'A')) {
        audition_zone(a);
        return;
    }
    if (!a->pick.on && !(on_wav(a) && a->row == 4)
            && !(a->field && on_seq(a) && cm_slot(a->col) >= 0
            && (ch == 'p' || ch == 'P' || ch == 's' || ch == 'S'
                || ch == 'd' || ch == 'D' || ch == 'b' || ch == 'B'))
            && k->kind == KEYIN_CHAR && !k->ctrl && !k->meta && (ch == 'p' || ch == 'P') && !shift) {
        a->playKeys = a->playKeys ? 0 : 1;
        hint(a, a->playKeys ? "Piano on" : "Piano off");
        return;
    }
    if (!a->pick.on && !(on_wav(a) && a->row == 4)
            && a->playKeys && k->kind == KEYIN_CHAR && !k->ctrl && !k->meta
            && !(a->field && on_seq(a) && cm_slot(a->col) >= 0
                && (ch == 'p' || ch == 'P' || ch == 's' || ch == 'S'
                    || ch == 'd' || ch == 'D' || ch == 'b' || ch == 'B'))) {
        int c;
        int pc;

        c = ch;
        if (c >= 'A' && c <= 'Z')
            c = c - 'A' + 'a';
        if (!shift && (c == 'z' || c == 'x')) {
            bump_key_oct(a, c == 'z' ? -1 : 1);
            return;
        }
        if (!shift && c == 'r' && a->field && on_seq(a) && is_note_col(a->col)) {
            write_step_note(a, -1);
            return;
        }
        if (!shift) {
            pc = piano_pc(c);
            if (pc >= 0) {
                if (a->field && on_seq(a) && is_note_col(a->col))
                    write_step_note(a, pc);
                else
                    play_piano(a, pc);
                return;
            }
        }
        if ((c >= 'a' && c <= 'z') || (ch >= '0' && ch <= '9'))
            return;
    }
    if (!a->pick.on && !(on_wav(a) && a->row == 4)
            && !k->ctrl && !k->meta && (ch == '_' || ch == '+')) {
        bump_key_oct(a, ch == '_' ? -1 : 1);
        return;
    }
    if (!a->pick.on && !k->ctrl && !k->meta
            && (a->knob >= 0 || on_seq(a) || on_kit(a))) {
        if (!a->field && k->kind == KEYIN_RETURN) {
            if (a->knob == 7) {
                a->jamOn = a->jamOn ? 0 : 1;
                hint(a, a->jamOn ? "Jam Sync on" : "Jam Sync off");
                return;
            }
            if (a->knob < 0 && on_kit(a) && a->kitRow == KIT_SHAPE) {
                wt_open(a);
                return;
            }
            a->field = 1;
            hint(a, "Editing");
            return;
        }
        if (a->field) {
            if (k->kind == KEYIN_ESCAPE) {
                a->digits = -1;
                a->digitN = 0;
                a->field = 0;
                a->playKeys = 0;
                return;
            }
            if (k->kind == KEYIN_RETURN) {
                if (!(a->playKeys && on_seq(a) && a->knob < 0)) {
                    commit_digits(a);
                    a->field = 0;
                    hint(a, "Locked");
                }
                return;
            }
            if (!a->playKeys
                    && (k->kind == KEYIN_UP || k->kind == KEYIN_DOWN
                        || k->kind == KEYIN_LEFT || k->kind == KEYIN_RIGHT)) {
                edit_open_value(a, k->kind);
                return;
            }
            if (!a->playKeys && k->kind == KEYIN_CHAR && !shift
                    && ch >= '0' && ch <= '9') {
                type_digit(a, ch - '0');
                return;
            }
            if (k->kind == KEYIN_CHAR && on_seq(a) && cm_slot(a->col) >= 0) {
                int c;
                int kind;
                int arg;

                c = ch;
                if (c >= 'A' && c <= 'Z')
                    c = c - 'A' + 'a';
                kind = 0;
                if (c == 'p')
                    kind = MIA_CMD_PROB;
                else if (c == 's')
                    kind = MIA_CMD_SWING;
                else if (c == 'd')
                    kind = MIA_CMD_SLIDE;
                else if (c == 'b')
                    kind = MIA_CMD_BPM;
                if (kind != 0) {
                    arg = 100;
                    if (kind == MIA_CMD_SLIDE)
                        arg = 0;
                    if (kind == MIA_CMD_BPM) {
                        arg = (int)(a->clock.tempo_x100 / 100U);
                        if (arg < 20)
                            arg = 20;
                        if (arg > 255)
                            arg = 255;
                    }
                    place_cmd(a, kind, arg, 1);
                    if (kind == MIA_CMD_PROB)
                        hint(a, "Probability");
                    else if (kind == MIA_CMD_SWING)
                        hint(a, "Swing");
                    else if (kind == MIA_CMD_SLIDE)
                        hint(a, "Slide");
                    else
                        hint(a, "BPM");
                    return;
                }
            }
            if (!a->playKeys && k->kind == KEYIN_CHAR) {
                int dir;
                int bareL;

                bareL = on_seq(a) && a->visual && !shift && (ch == 'l' || ch == 'L');
                dir = nav_dir(ch);
                if (dir != 0 && !bareL) {
                    edit_open_value(a, dir);
                    return;
                }
                a->digits = -1;
                a->digitN = 0;
                a->field = 0;
                if (ch == 's' || ch == 'S' || ch == 'p' || ch == 'P'
                        || ch == 'd' || ch == 'D' || ch == 'b' || ch == 'B')
                    return;
            }
        }
    }
    if (!a->pick.on && !k->meta && !k->ctrl
            && (k->kind == KEYIN_UP || k->kind == KEYIN_DOWN
                || k->kind == KEYIN_LEFT || k->kind == KEYIN_RIGHT))
        return;
    moved = *k;
    /* Option-i j k l still edit. L sets a loop only while highlighting.
       Shift-i k j l jump the cursor by 10. */
    if (!a->pick.on && !moved.ctrl && moved.kind == KEYIN_CHAR) {
        int dir;
        int bareL;
        int typingName;

        typingName = on_wav(a) && a->field && a->row == 4;
        bareL = on_seq(a) && a->visual && !moved.meta && !moved.shift
            && (moved.ch == 'l' || moved.ch == 'L');
        dir = nav_dir(moved.ch);
        if (dir != 0 && !bareL && !typingName)
            moved.kind = dir;
    }
    k = &moved;
    if (a->pick.on) {
        picker_key(a, k);
        return;
    }
    if (!on_wav(a) && !k->ctrl && !k->meta && ch == '`') {
        goto_page(a, PAGE_HELP);
        return;
    }
    if (!on_wav(a) && !on_help(a) && !k->ctrl && !k->meta && ch == '~') {
        goto_page(a, PAGE_SET);
        return;
    }
    if (!on_wav(a) && !on_help(a)) {
        page = channel_page(ch, shift || k->ctrl);
        if (page >= 0) {
            goto_page(a, page);
            return;
        }
    }
    if (on_wav(a)) {
        wav_key(a, k);
        return;
    }
    if (ch == ' ' && k->shift && !k->ctrl && !k->meta) {
        play_from_row(a, 0);
        return;
    }
    if (ch == ' ' && k->ctrl && !k->meta) {
        play_from_row(a, on_seq(a) ? a->row : 0);
        return;
    }
    if (a->knob >= 0 && (k->kind == KEYIN_LEFT || k->kind == KEYIN_RIGHT
            || k->kind == KEYIN_UP || k->kind == KEYIN_DOWN || k->kind == KEYIN_RETURN)) {
        if (k->kind == KEYIN_LEFT) {
            if (k->meta)
                nudge_knob(a, 0, -1);
            else {
                a->knob = -1;
                reveal(a);
            }
        } else if (k->kind == KEYIN_RIGHT) {
            if (k->meta)
                nudge_knob(a, 0, 1);
        } else if (k->kind == KEYIN_UP) {
            if (k->meta)
                nudge_knob(a, 1, 1);
            else
                a->knob = side_step(a->knob, -1);
        } else if (k->meta && k->kind != KEYIN_RETURN) {
            nudge_knob(a, 1, -1);
        } else if (k->kind == KEYIN_DOWN) {
            a->knob = side_step(a->knob, 1);
        } else {
            a->knob = -1;
            reveal(a);
        }
        return;
    }
    if (on_help(a) && k->kind == KEYIN_ESCAPE) {
        int back;

        back = a->helpBack;
        if (back < 0 || back == PAGE_HELP)
            back = 0;
        goto_page(a, back);
        return;
    }
    if (on_set(a)) {
        if (k->kind == KEYIN_ESCAPE) {
            goto_page(a, a->backPage);
            return;
        }
        if (k->ctrl && !k->meta && (k->kind == KEYIN_UP || k->kind == KEYIN_DOWN
                || k->kind == KEYIN_LEFT || k->kind == KEYIN_RIGHT)) {
            move_page(a, k->kind);
            return;
        }
    }
    if (on_set(a)) {
        if (k->kind == KEYIN_RETURN || (ch == ' ' && !k->ctrl && !k->meta)) {
            a->followPlay = a->followPlay ? 0 : 1;
            hint(a, a->followPlay ? "Playhead scrolls the page" : "Playhead stays put");
        }
        return;
    }
    if (on_help(a)) {
        if (ch == ' ') {
            toggle_local(a);
            return;
        }
        if (ch == ',' || ch == '<') {
            launch_scene_at(a, a->scene <= 0 ? MIA_SCENES - 1 : a->scene - 1,
                (ch == '<' || shift) ? 1 : 0);
            return;
        }
        if (ch == '.' || ch == '>') {
            launch_scene_at(a, a->scene >= MIA_SCENES - 1 ? 0 : a->scene + 1,
                (ch == '>' || shift) ? 1 : 0);
            return;
        }
        if (ch == ';') {
            step_pattern(a, -1, 0);
            return;
        }
        if (ch == '\'') {
            step_pattern(a, 1, 0);
            return;
        }
        if (ch == ':') {
            step_pattern(a, -1, 1);
            return;
        }
        if (ch == '"') {
            step_pattern(a, 1, 1);
            return;
        }
        if (k->kind == KEYIN_UP && a->helpTop > 0) {
            a->helpTop -= k->meta ? 10 : 1;
            if (a->helpTop < 0)
                a->helpTop = 0;
        }
        if (k->kind == KEYIN_DOWN) {
            int n;
            int step;

            n = help_count();
            step = k->meta ? 10 : 1;
            if (a->helpTop < n - 1)
                a->helpTop += step;
            if (a->helpTop > n - 1)
                a->helpTop = n - 1;
        }
        return;
    }
    if (k->kind == KEYIN_LEFT) {
        if (k->ctrl && !k->meta) {
            move_page(a, KEYIN_LEFT);
            return;
        }
        if (shift && !k->ctrl && !k->meta && on_seq(a)) {
            move_col(a, -10);
            return;
        }
        if (k->meta && on_ins(a))
            nudge_ins(a, 0, -1);
        else if (k->meta && on_chain(a))
            nudge_chain(a, -1);
        else if (k->meta && on_kit(a))
            kit_nudge(a, 0, -1);
        else if (k->meta && on_scene(a))
            nudge_scene(a, -4);
        else if (k->meta && on_mix(a))
            nudge_mix(a, -10);
        else if (k->meta && on_jam(a))
            nudge_jam(a, -10);
        else if (k->meta && on_seq(a))
            nudge_cell(a, note_octave_step(a) ? -12 : (a->col == COL_SU || a->col == COL_DU) ? -50 : -10);
        else if (k->meta && on_env(a))
            cycle_env(a, -10);
        else if (k->meta && on_lfo(a))
            cycle_lfo(a, -10);
        else if (on_ins(a))
            move_ins(a, -1);
        else if (on_chain(a))
            move_col(a, -1);
        else if (on_kit(a)) {
            if (!a->field && (kit_fx(a->kitRow) || kit_machine(a->kitRow))) {
                int slot;
                int mach;
                int left;

                if (kit_fx(a->kitRow))
                    slot = kit_fx_slot(kit_inst(a), a->kitRow);
                else
                    slot = machine_slot(kit_inst(a), a->kitRow);
                mach = kit_fx(a->kitRow) ? row_at_machine_slot(kit_inst(a), slot) : -1;
                if (mach >= 0) {
                    commit_digits(a);
                    a->kitRow = mach;
                    return;
                }
                left = kit_left_at_slot(slot);
                if (left >= 0) {
                    commit_digits(a);
                    a->kitRow = left;
                } else if (kit_machine(a->kitRow)) {
                    commit_digits(a);
                    a->kitRow = 0;
                }
                return;
            }
            move_col(a, -1);
        }
        else if (on_scene(a))
            move_scene(a, 0, -1);
        else if (on_mix(a))
            move_mix(a, 0, -1);
        else if (on_jam(a)) {
            commit_digits(a);
            a->col--;
            clamp_cursor(a);
        } else
            move_col(a, -1);
        return;
    }
    if (k->kind == KEYIN_RIGHT) {
        if (k->ctrl && !k->meta) {
            move_page(a, KEYIN_RIGHT);
            return;
        }
        if (shift && !k->ctrl && !k->meta && on_seq(a)) {
            move_col(a, 10);
            return;
        }
        if (!k->meta && !shift && at_right_edge(a)) {
            enter_side(a);
            return;
        }
        if (k->meta && on_ins(a))
            nudge_ins(a, 0, 1);
        else if (k->meta && on_chain(a))
            nudge_chain(a, 1);
        else if (k->meta && on_kit(a))
            kit_nudge(a, 0, 1);
        else if (k->meta && on_scene(a))
            nudge_scene(a, 4);
        else if (k->meta && on_mix(a))
            nudge_mix(a, 10);
        else if (k->meta && on_jam(a))
            nudge_jam(a, 10);
        else if (k->meta && on_seq(a))
            nudge_cell(a, note_octave_step(a) ? 12 : (a->col == COL_SU || a->col == COL_DU) ? 50 : 10);
        else if (k->meta && on_env(a))
            cycle_env(a, 10);
        else if (k->meta && on_lfo(a))
            cycle_lfo(a, 10);
        else if (on_ins(a))
            move_ins(a, 1);
        else if (on_chain(a))
            move_col(a, 1);
        else if (on_kit(a)) {
            if (!a->field && kit_machine(a->kitRow)) {
                int fx;

                fx = kit_fx_at_slot(kit_inst(a),
                    machine_slot(kit_inst(a), a->kitRow));
                if (fx >= 0) {
                    commit_digits(a);
                    a->kitRow = fx;
                }
                return;
            }
            if (!a->field && kit_fx(a->kitRow))
                return;
            if (!a->field) {
                int slot;
                int fx;
                int mach;

                slot = kit_left_slot(a->kitRow);
                mach = row_at_machine_slot(kit_inst(a), slot);
                if (mach >= 0 && (a->kitRow < KIT_LFO0 || a->kitCol >= 6)) {
                    commit_digits(a);
                    a->kitRow = mach;
                    return;
                }
                fx = kit_fx_at_slot(kit_inst(a), slot);
                if (fx >= 0 && a->kitCol <= 0) {
                    commit_digits(a);
                    a->kitRow = fx;
                    return;
                }
            }
            move_col(a, 1);
        }
        else if (on_scene(a))
            move_scene(a, 0, 1);
        else if (on_mix(a))
            move_mix(a, 0, 1);
        else if (on_jam(a)) {
            commit_digits(a);
            a->col++;
            clamp_cursor(a);
        } else
            move_col(a, 1);
        return;
    }
    if (k->kind == KEYIN_UP) {
        if (k->ctrl && !k->meta) {
            move_page(a, KEYIN_UP);
            return;
        }
        if (k->meta && on_ins(a))
            nudge_ins(a, 1, 1);
        else if (k->meta && on_chain(a))
            nudge_chain(a, 1);
        else if (k->meta && on_kit(a))
            kit_nudge(a, 1, 1);
        else if (k->meta && on_scene(a))
            nudge_scene(a, 1);
        else if (k->meta && on_mix(a))
            nudge_mix(a, 1);
        else if (k->meta && on_jam(a))
            nudge_jam(a, 1);
        else if (k->meta && k->ctrl && on_seq(a))
            move_row(a, -10);
        else if (k->meta && on_seq(a))
            nudge_cell(a, 1);
        else if (shift && !k->ctrl && !k->meta
                && (on_seq(a) || on_kit(a) || on_scene(a) || on_chain(a)))
            move_row(a, -10);
        else if (shift && !k->ctrl && !k->meta && on_lfo(a)) {
            a->lfo -= 10;
            if (a->lfo < 0)
                a->lfo = 0;
        } else if (shift && !k->ctrl && !k->meta && on_env(a)) {
            a->env -= 10;
            if (a->env < 0)
                a->env = 0;
        } else if (k->meta && on_env(a))
            cycle_env(a, 1);
        else if (k->meta && on_lfo(a))
            cycle_lfo(a, 1);
        else if (on_ins(a))
            move_ins(a, -1);
        else if (on_chain(a))
            move_row(a, -1);
        else if (on_kit(a))
            move_row(a, -1);
        else if (on_scene(a))
            move_scene(a, -1, 0);
        else if (on_mix(a))
            move_mix(a, -1, 0);
        else if (on_jam(a))
            return;
        else if (on_lfo(a)) {
            commit_digits(a);
            a->lfo--;
            clamp_cursor(a);
        } else if (on_env(a)) {
            commit_digits(a);
            a->env--;
            clamp_cursor(a);
        } else
            move_row(a, -1);
        return;
    }
    if (k->kind == KEYIN_RETURN && on_scene(a)) {
        if (a->col >= MIA_CHANNELS && a->digitN >= 2)
            commit_digits(a);
        launch_scene_at(a, a->row, 0);
        return;
    }
    if (k->kind == KEYIN_DOWN || k->kind == KEYIN_RETURN) {
        if (k->kind == KEYIN_DOWN && k->ctrl && !k->meta) {
            move_page(a, KEYIN_DOWN);
            return;
        }
        if (k->meta && k->kind != KEYIN_RETURN && on_ins(a))
            nudge_ins(a, 1, -1);
        else if (k->meta && k->kind != KEYIN_RETURN && on_chain(a))
            nudge_chain(a, -1);
        else if (k->meta && k->kind != KEYIN_RETURN && on_kit(a))
            kit_nudge(a, 1, -1);
        else if (k->meta && k->kind != KEYIN_RETURN && on_scene(a))
            nudge_scene(a, -1);
        else if (k->meta && k->kind != KEYIN_RETURN && on_mix(a))
            nudge_mix(a, -1);
        else if (k->meta && k->kind != KEYIN_RETURN && on_jam(a))
            nudge_jam(a, -1);
        else if (k->meta && k->ctrl && k->kind != KEYIN_RETURN && on_seq(a))
            move_row(a, 10);
        else if (k->meta && k->kind != KEYIN_RETURN && on_seq(a))
            nudge_cell(a, -1);
        else if (shift && !k->ctrl && !k->meta && k->kind == KEYIN_DOWN
                && (on_seq(a) || on_kit(a) || on_scene(a) || on_chain(a)))
            move_row(a, 10);
        else if (shift && !k->ctrl && !k->meta && k->kind == KEYIN_DOWN && on_lfo(a)) {
            a->lfo += 10;
            if (a->lfo >= MIA_LFOS)
                a->lfo = MIA_LFOS - 1;
        } else if (shift && !k->ctrl && !k->meta && k->kind == KEYIN_DOWN && on_env(a)) {
            a->env += 10;
            if (a->env >= MIA_ENVS)
                a->env = MIA_ENVS - 1;
        } else if (k->meta && k->kind != KEYIN_RETURN && on_env(a))
            cycle_env(a, -1);
        else if (k->meta && k->kind != KEYIN_RETURN && on_lfo(a))
            cycle_lfo(a, -1);
        else if (on_ins(a))
            move_ins(a, 1);
        else if (on_chain(a))
            move_row(a, 1);
        else if (on_kit(a))
            move_row(a, 1);
        else if (on_scene(a))
            move_scene(a, 1, 0);
        else if (on_mix(a))
            move_mix(a, 1, 0);
        else if (on_jam(a)) {
            if (k->kind == KEYIN_RETURN) {
                a->jamOn = a->jamOn ? 0 : 1;
                hint(a, a->jamOn ? "Jam Sync on" : "Jam Sync off");
            }
        } else if (on_lfo(a)) {
            commit_digits(a);
            a->lfo++;
            clamp_cursor(a);
        } else if (on_env(a)) {
            commit_digits(a);
            a->env++;
            clamp_cursor(a);
        } else
            move_row(a, 1);
        return;
    }
    if (k->kind == KEYIN_TAB || k->kind == KEYIN_BACKTAB) {
        int back;

        commit_digits(a);
        a->knob = -1;
        back = shift || k->kind == KEYIN_BACKTAB;
        if (on_lfo(a)) {
            if (back)
                a->lfo = (a->lfo + MIA_LFOS - 1) % MIA_LFOS;
            else
                a->lfo = (a->lfo + 1) % MIA_LFOS;
        } else if (on_env(a)) {
            if (back)
                a->env = (a->env + MIA_ENVS - 1) % MIA_ENVS;
            else
                a->env = (a->env + 1) % MIA_ENVS;
        } else if (on_seq(a)) {
            if (back)
                a->page = (a->page <= 0) ? MIA_CHANNELS - 1 : a->page - 1;
            else
                a->page = (a->page >= MIA_CHANNELS - 1) ? 0 : a->page + 1;
            a->ch = a->page;
        }
        clamp_cursor(a);
        return;
    }
    if (k->kind == KEYIN_ESCAPE && a->visual) {
        a->visual = 0;
        return;
    }
    if (k->kind == KEYIN_DELETE) {
        if (on_seq(a) && shift && !k->ctrl && !k->meta) {
            a->field = 0;
            if (a->visual)
                clear_block(a);
            else
                clear_line(a);
            return;
        }
        if (on_seq(a)) {
            a->field = 0;
            clear_cell(a);
            return;
        }
        if (on_mix(a)) {
            a->digits = -1;
            a->digitN = 0;
            if (a->row >= 0 && a->row < MIA_CHANNELS && a->col == 1)
                a->song.ch[a->row].mixPan = 128;
            else if (a->row >= 0 && a->row < MIA_CHANNELS)
                a->song.ch[a->row].mixVol = 0;
        } else if (on_lfo(a) && a->col == 4) {
            a->digits = -1;
            a->digitN = 0;
            cur_lfo(a)->depth = 0;
        } else {
            clear_cell(a);
        }
        return;
    }
    if (!shift && !k->ctrl && !k->meta && on_seq(a) && (ch == '0' || ch == '9')) {
        step_pattern(a, ch == '9' ? 1 : -1, 0);
        return;
    }
    if (!shift && !k->ctrl && !k->meta && ch == 'w') {
        open_this_kit(a, KIT_LFO0);
        return;
    }
    if (!shift && !k->ctrl && !k->meta && ch == 'e') {
        open_this_kit(a, KIT_ENV0);
        return;
    }
    if (ch >= '0' && ch <= '9' && shift && !k->ctrl && !k->meta) {
        int digit;

        digit = ch - '0';
        if (a->knob == 3) {
            int n;

            n = (a->digits < 0) ? digit : a->digits * 10 + digit;
            a->digits = n;
            a->digitN++;
            if (n == 0 || n > 1 || a->digitN >= 2) {
                if (n < 1)
                    n = 1;
                if (n > MIA_SCENES)
                    n = MIA_SCENES;
                launch_scene_at(a, n - 1, 0);
                a->digits = -1;
                a->digitN = 0;
            }
            return;
        }
        if (a->knob == 4 && on_seq(a)) {
            int n;

            n = (a->digits < 0) ? digit : a->digits * 10 + digit;
            a->digits = n;
            a->digitN++;
            if (n == 0 || n > 1 || a->digitN >= 2) {
                if (n > MIA_KITS)
                    n = MIA_KITS;
                edit_of(a)->kit = (unsigned char)n;
                a->digits = -1;
                a->digitN = 0;
                hint(a, n == 0 ? "Kit off" : "Kit");
            }
            return;
        }
        if (a->knob >= 0)
            return;
        if (on_ins(a)) {
            if (a->col == 0 && digit >= 1 && digit <= MIA_CHANNELS) {
                a->ch = digit - 1;
                a->digits = -1;
                a->digitN = 0;
            } else if (a->col != 3 && a->col != 7) {
                type_digit(a, digit);
            }
        }         else if (on_scene(a) || on_chain(a))
            type_digit(a, digit);
        else if (on_kit(a))
            ;
        else if (on_mix(a))
            type_digit(a, digit);
        else if (on_seq(a))
            ;
        else if (on_env(a) && a->col == 0 && digit >= 1 && digit <= MIA_CHANNELS) {
            cur_env(a)->track = (unsigned char)(digit - 1);
            a->digits = -1;
        } else if (on_env(a) && a->col >= 1 && a->col <= 3)
            type_digit(a, digit);
        else if (on_lfo(a) && a->col == 6)
            type_digit(a, digit);
        else if (a->col == 0 && digit >= 1 && digit <= MIA_CHANNELS
                && !track_is_lfo(cur_lfo(a)->track)) {
            cur_lfo(a)->track = (unsigned char)(digit - 1);
            a->digits = -1;
        } else if (a->col == 3 || a->col == 4 || (on_lfo(a) && a->col == 6))
            type_digit(a, digit);
        return;
    }
    if (!shift && !k->ctrl && !k->meta && ch == 'l' && on_seq(a) && a->visual) {
        toggle_loop(a);
        return;
    }
    if (!shift && !k->ctrl && !k->meta && ch == 'v') {
        if (on_seq(a)) {
            commit_digits(a);
            a->visual = 1;
            a->visRow = a->row;
            hint(a, "Visual. Escape leaves it.");
            return;
        }
        paste_cell(a);
        return;
    }
    if (!shift && !k->ctrl && !k->meta && ch == 'c') {
        if (on_seq(a)) {
            copy_block(a);
            return;
        }
        copy_cell(a);
        return;
    }
    if (!shift && !k->ctrl && !k->meta && ch == 'g') {
        open_this_kit(a, 0);
        return;
    }
    if (!shift && !k->ctrl && !k->meta && ch == 'n') {
        goto_page(a, PAGE_CHAIN);
        return;
    }
    if ((ch == 'h' || ch == 'H') && !shift && !k->ctrl && !k->meta) {
        hold_cell(a);
        return;
    }
    if ((ch == 'f' || ch == 'F') && !k->ctrl && !k->meta && !a->playKeys) {
        a->followPlay = a->followPlay ? 0 : 1;
        hint(a, a->followPlay ? "Follow playhead" : "Stick to cursor");
        return;
    }
    if ((ch == 'm' || ch == 'M') && !shift && !k->ctrl && !k->meta) {
        toggle_mute(a);
        return;
    }
    if (ch == ' ' && !k->ctrl && !k->meta) {
        toggle_local(a);
        return;
    }
    if ((ch == 'z' || ch == 'Z') && on_seq(a) && !shift && !k->ctrl && !k->meta) {
        a->song.ch[a->ch].hzMode = a->song.ch[a->ch].hzMode ? 0 : 1;
        hint(a, a->song.ch[a->ch].hzMode ? "Pitch in Hz" : "Pitch as notes");
        return;
    }
    if ((ch == 's' || ch == 'S') && !shift && !k->ctrl && !k->meta && !a->field) {
        toggle_solo(a);
        return;
    }
    if ((ch == 'o' || ch == 'O') && (on_seq(a) || on_kit(a) || on_ins(a))
            && !shift && !k->ctrl && !k->meta) {
        picker_start(a, PICK_WAV);
        return;
    }
    if ((ch == 'x' || ch == 'X') && (on_seq(a) || on_kit(a) || on_ins(a))
            && !shift && !k->ctrl && !k->meta) {
        clear_wav(a);
        return;
    }
    if ((ch == 'r' || ch == 'R') && shift && !k->ctrl && !k->meta
            && !(on_wav(a) && a->row == 4)) {
        cursor_edge(a, 0);
        return;
    }
    if ((ch == 'b' || ch == 'B') && shift && !k->ctrl && !k->meta) {
        cursor_edge(a, 1);
        return;
    }
    if ((on_ins(a) || on_kit(a)) && !k->ctrl && !k->meta && (ch == '[' || ch == ']')) {
        a->zone += (ch == ']') ? 1 : -1;
        if (a->zone < 0)
            a->zone = MIA_ZONES - 1;
        if (a->zone >= MIA_ZONES)
            a->zone = 0;
        hint(a, "Sample slot");
        return;
    }
    if ((on_ins(a) || on_kit(a)) && !k->ctrl && !k->meta
            && (ch == ';' || ch == '\'' || ch == ':' || ch == '"')) {
        int hiEdge;
        int dir;

        hiEdge = (ch == ':' || ch == '"');
        dir = (ch == ';' || ch == ':') ? -1 : 1;
        nudge_zone_edge(a, hiEdge, dir);
        return;
    }
    if (ch == '[') {
        if (on_lfo(a))
            cycle_lfo(a, -1);
        else if (on_env(a))
            cycle_env(a, -1);
        else if (on_seq(a))
            cycle_div(a, -1);
        return;
    }
    if (ch == ']') {
        if (on_lfo(a))
            cycle_lfo(a, 1);
        else if (on_env(a))
            cycle_env(a, 1);
        else if (on_seq(a))
            cycle_div(a, 1);
        return;
    }
    if (on_seq(a) && ch == '-') {
        commit_digits(a);
        remove_row(a);
        return;
    }
    if (on_seq(a) && ch == '=') {
        commit_digits(a);
        add_row(a);
        return;
    }
    if (ch == ',' || ch == '<') {
        launch_scene_at(a, a->scene <= 0 ? MIA_SCENES - 1 : a->scene - 1,
            (ch == '<' || shift) ? 1 : 0);
        return;
    }
    if (ch == '.' || ch == '>') {
        launch_scene_at(a, a->scene >= MIA_SCENES - 1 ? 0 : a->scene + 1,
            (ch == '>' || shift) ? 1 : 0);
        return;
    }
    if (ch == ';') {
        step_pattern(a, -1, 0);
        return;
    }
    if (ch == '\'') {
        step_pattern(a, 1, 0);
        return;
    }
    if (ch == ':') {
        step_pattern(a, -1, 1);
        return;
    }
    if (ch == '"') {
        step_pattern(a, 1, 1);
        return;
    }
}

void app_key(App *app, const KeyIn *key)
{
    MiaSong *was;
    Snap *snap;
    int same;
    int undoKey;
    int redoKey;
    int typingName;

    if (app == NULL || key == NULL)
        return;
    pthread_mutex_lock(&app->mu);
    /* The export file name is text. u and r type there, they do not undo. */
    typingName = (on_wav(app) && app->row == 4)
        || (app->pick.on && app->pick.mode == PICK_SAVE && app->pick.editing);
    undoKey = key->kind == KEYIN_CHAR && (key->ch == 'u' || key->ch == 'U')
        && !key->shift && !key->ctrl && !key->meta && !app->playKeys
        && !typingName;
    redoKey = key->kind == KEYIN_CHAR && (key->ch == 'r' || key->ch == 'R')
        && !key->shift && !key->ctrl && !key->meta && !app->playKeys
        && !typingName;
    if (undoKey) {
        hist_undo(app);
        pthread_mutex_unlock(&app->mu);
        return;
    }
    if (redoKey) {
        hist_redo(app);
        pthread_mutex_unlock(&app->mu);
        return;
    }
    was = (MiaSong *)malloc(sizeof *was);
    if (was != 0)
        *was = app->song;
    dispatch(app, key);
    same = was != 0 && memcmp(was, &app->song, sizeof *was) == 0;
    snap = 0;
    if (!same)
        snap = snap_shallow(&app->song);
    pthread_mutex_unlock(&app->mu);
    free(was);
    if (snap != 0) {
        snap_own_samples(snap);
        hist_clear(app->redoHist, &app->redoN);
        hist_push(app->undoHist, &app->undoN, snap);
    }
}

static int is_sharp(int pc)
{
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

static void note_text(char *dst, int dstLen, unsigned char note)
{
    static const char letter[12] = {
        'C', 'C', 'D', 'D', 'E', 'F', 'F', 'G', 'G', 'A', 'A', 'B'
    };
    int n;
    int pc;
    int oct;

    if (note == MIA_NOTE_REST) {
        snprintf(dst, (size_t)dstLen, "---");
        return;
    }
    if (note == MIA_NOTE_TIE) {
        snprintf(dst, (size_t)dstLen, "tie");
        return;
    }
    n = note;
    if (n > 127)
        n = 127;
    pc = n % 12;
    oct = n / 12 - 1;
    if (oct < 0)
        snprintf(dst, (size_t)dstLen, "%c-1%s", letter[pc], is_sharp(pc) ? "#" : "");
    else
        snprintf(dst, (size_t)dstLen, "%c%d%s", letter[pc], oct, is_sharp(pc) ? "#" : "");
}

static void pan_text(char *dst, int dstLen, unsigned char pan)
{
    const char *side;

    if (pan < 0x70)
        side = "left";
    else if (pan > 0x90)
        side = "right";
    else
        side = "center";
    snprintf(dst, (size_t)dstLen, "%d %s", pan, side);
}

static void p4_text(char *dst, int dstLen, int inst, unsigned char p4)
{
    if (inst == MIA_SINE)
        snprintf(dst, (size_t)dstLen, "harm %d", p4);
    else if (inst == MIA_SQUARE)
        snprintf(dst, (size_t)dstLen, "width %d", p4);
    else if (inst == MIA_NOISE)
        snprintf(dst, (size_t)dstLen, "loop %dms", mia_ms_from_samples((int)mia_loop_frames(p4)));
    else
        snprintf(dst, (size_t)dstLen, "start %d%%", mia_wav_start_percent(p4));
}

static void dashes(char *dst, int dstLen, int n)
{
    int i;

    if (n < 1)
        n = 1;
    if (n >= dstLen)
        n = dstLen - 1;
    for (i = 0; i < n; i++)
        dst[i] = '-';
    dst[n] = 0;
}

static void format_gate(char *dst, int dstLen, unsigned short b)
{
    if (b == 0) {
        dashes(dst, dstLen, 4);
        return;
    }
    if (b == MIA_GATE_HOLD) {
        snprintf(dst, (size_t)dstLen, "hold");
        return;
    }
    snprintf(dst, (size_t)dstLen, "%4d", (int)b);
}

static void cmd_text(char *dst, int dstLen, int kind, int arg)
{
    if (kind == MIA_CMD_PROB)
        snprintf(dst, (size_t)dstLen, "P%3d", arg);
    else if (kind == MIA_CMD_SWING)
        snprintf(dst, (size_t)dstLen, "S%+4d", arg - 100);
    else if (kind == MIA_CMD_SLIDE)
        snprintf(dst, (size_t)dstLen, "SL");
    else if (kind == MIA_CMD_BPM)
        snprintf(dst, (size_t)dstLen, "B%3d", arg);
    else
        dst[0] = 0;
}

static int place_cmd(App *a, int kind, int arg, int keep)
{
    MiaStep *st;
    int slot;

    if (a->row < 0 || a->row >= edit_of(a)->length)
        return -1;
    st = &edit_of(a)->step[a->row];
    slot = cm_slot(a->col);
    if (slot < 0) {
        for (slot = 0; slot < MIA_CMDS; slot++) {
            if (st->cmd[slot] == MIA_CMD_NONE || st->cmd[slot] == (unsigned char)kind)
                break;
        }
        if (slot >= MIA_CMDS)
            slot = 0;
    }
    if (!(keep && st->cmd[slot] == (unsigned char)kind)) {
        st->cmd[slot] = (unsigned char)kind;
        st->cmdArg[slot] = (unsigned char)arg;
    }
    return slot;
}

static void cell_text(App *a, char *dst, int dstLen, int ch, int row, int col)
{
    MiaStep *st;
    char note[16];
    int typing;

    dst[0] = 0;
    typing = (on_seq(a) && a->digits >= 0 && ch == a->ch && row == a->row && col == a->col);
    if (typing && (col >= 1 || (col == 0 && a->song.ch[ch].hzMode
            && a->song.ch[ch].instrument != MIA_NOISE))) {
        if (col == 0 || cm_slot(col) >= 0 || col == COL_FL)
            snprintf(dst, (size_t)dstLen, "%d", a->digits);
        else if (col == COL_AK || col == COL_SU || col == COL_DU)
            snprintf(dst, (size_t)dstLen, "%4d", a->digits);
        else
            snprintf(dst, (size_t)dstLen, "%3d", a->digits);
        return;
    }
    st = &edit_of_ch(a, ch)->step[row];
    if (is_note_col(col)) {
        if (col == 0 && a->song.ch[ch].hzMode && a->song.ch[ch].instrument != MIA_NOISE
                && st->note != MIA_NOTE_REST && st->note != MIA_NOTE_TIE) {
            int hz;

            hz = (int)st->hz;
            if (hz < 1)
                hz = mia_hz_from_note(st->note);
            snprintf(dst, (size_t)dstLen, "%d", hz);
        } else {
            unsigned char n;

            n = *note_ptr(st, col);
            note_text(note, (int)sizeof note, n);
            snprintf(dst, (size_t)dstLen, "%s", note);
        }
    } else if (col == COL_VL) {
        if (st->amp == 0)
            dashes(dst, (int)dstLen, 3);
        else
            snprintf(dst, (size_t)dstLen, "%3d", st->amp);
    } else if (col == COL_PN) {
        if (st->pan == 0)
            dashes(dst, (int)dstLen, 3);
        else
            snprintf(dst, (size_t)dstLen, "%3d", st->pan);
    } else if (col == COL_P4) {
        if (st->p4 == 0)
            dashes(dst, (int)dstLen, 3);
        else
            snprintf(dst, (size_t)dstLen, "%3d", st->p4);
    } else if (col == COL_AK) {
        if (mia_ms_of_attack(st->atk) == 0)
            dashes(dst, (int)dstLen, 4);
        else
            snprintf(dst, (size_t)dstLen, "%4d", mia_ms_of_attack(st->atk));
    } else if (col == COL_SU) {
        format_gate(dst, dstLen, st->sus);
    } else if (cm_slot(col) >= 0) {
        cmd_text(dst, dstLen, (int)st->cmd[cm_slot(col)], (int)st->cmdArg[cm_slot(col)]);
    } else if (col == COL_FL) {
        if (st->filt == 1)
            snprintf(dst, (size_t)dstLen, "LP %5d", (int)st->cut);
        else if (st->filt == 2)
            snprintf(dst, (size_t)dstLen, "HP %5d", (int)st->cut);
        else
            snprintf(dst, (size_t)dstLen, "off");
    } else {
        format_gate(dst, dstLen, st->dur);
    }
}

static void describe(App *a, char *dst, int dstLen)
{
    MiaChannel *ch;
    MiaStep *st;
    char note[48];
    char pan[24];
    char p4[32];
    char sus[16];
    char dur[16];
    char file[40];
    char filt[24];
    int atkMs;
    int susMs;
    int durMs;

    ch = &a->song.ch[a->ch];
    if (a->row < 0 || a->row >= (int)edit_of(a)->length) {
        snprintf(dst, (size_t)dstLen, "ch%d %s", a->ch + 1, mia_inst_name(ch->instrument));
        return;
    }
    st = &edit_of(a)->step[a->row];
    note_text(note, (int)sizeof note, st->note);
    if (ch->instrument == MIA_NOISE && st->note > 0 && st->note < 128) {
        int held;
        char tmp[48];

        held = mia_noise_hold(st->note);
        if (held <= 1)
            snprintf(tmp, sizeof tmp, "%s  s+h off", note);
        else
            snprintf(tmp, sizeof tmp, "%s  s+h %d", note, held);
        snprintf(note, sizeof note, "%s", tmp);
    }
    if (ch->hzMode && ch->instrument != MIA_NOISE
            && st->note != MIA_NOTE_REST && st->note != MIA_NOTE_TIE) {
        int hz;

        hz = (int)st->hz;
        if (hz < 1)
            hz = mia_hz_from_note(st->note);
        snprintf(note, sizeof note, "%dHz", hz);
    }
    pan_text(pan, (int)sizeof pan, st->pan);
    p4_text(p4, (int)sizeof p4, ch->instrument, st->p4);
    atkMs = mia_ms_of_attack(st->atk);
    susMs = mia_ms_of_gate(st->sus);
    durMs = mia_ms_of_gate(st->dur);
    if (susMs < 0)
        snprintf(sus, sizeof sus, "hold");
    else
        snprintf(sus, sizeof sus, "%dms", susMs);
    if (durMs < 0)
        snprintf(dur, sizeof dur, "hold");
    else
        snprintf(dur, sizeof dur, "%dms", durMs);
    if (st->filt == 1)
        snprintf(filt, sizeof filt, "lp %dHz", (int)st->cut);
    else if (st->filt == 2)
        snprintf(filt, sizeof filt, "hp %dHz", (int)st->cut);
    else
        snprintf(filt, sizeof filt, "filter off");
    file[0] = 0;
    if (ch->instrument == MIA_WAV) {
        if (ch->fileName[0] == 0)
            snprintf(file, sizeof file, "no file");
        else
            snprintf(file, sizeof file, "%s", ch->fileName);
    }
    if (on_seq(a) && a->digits >= 0)
        snprintf(dst, (size_t)dstLen,
            "ch%d %s  row %d  %s  vol %d  pan %s  %s  atk %dms  fade %s  full %s  %s  typing %d",
            a->ch + 1, mia_inst_name(ch->instrument), a->row, note,
            st->amp, pan, p4, atkMs, sus, dur, filt, a->digits);
    else
        snprintf(dst, (size_t)dstLen,
            "ch%d %s  row %d  %s  vol %d  pan %s  %s  atk %dms  fade %s  full %s  %s %s",
            a->ch + 1, mia_inst_name(ch->instrument), a->row, note,
            st->amp, pan, p4, atkMs, sus, dur, filt, file);
}

static const char *shape_name(int shape)
{
    if (shape == MIA_LFO_SQUARE)
        return "square";
    if (shape == MIA_LFO_SAW)
        return "saw";
    if (shape == MIA_LFO_ISAW)
        return "inv saw";
    return "sine";
}

static void track_text(char *dst, int dstLen, int track)
{
    if (track_is_lfo(track))
        snprintf(dst, (size_t)dstLen, "L%d", track - MIA_CHANNELS + 1);
    else {
        if (track < 0 || track >= MIA_CHANNELS)
            track = 0;
        snprintf(dst, (size_t)dstLen, "%d", track + 1);
    }
}

static const char *dest_name(int dest, int track)
{
    if (track_is_lfo(track))
        return dest == 1 ? "rate" : "depth";
    if (dest == MIA_DEST_VOL)
        return "volume";
    if (dest == MIA_DEST_PAN)
        return "pan";
    if (dest == MIA_DEST_P4)
        return "p4";
    if (dest == MIA_DEST_ATK)
        return "attack";
    if (dest == MIA_DEST_SUS)
        return "sustain";
    if (dest == MIA_DEST_DUR)
        return "duration";
    if (dest == MIA_DEST_CUT)
        return "cutoff";
    if (dest == MIA_DEST_LFO)
        return "lfo depth";
    if (dest == MIA_DEST_LFO_RATE)
        return "lfo speed";
    return "pitch";
}

static void rate_text(char *dst, int dstLen, const MiaLfo *lfo, int typing, int digits)
{
    int whole;
    int frac;

    if (typing) {
        snprintf(dst, (size_t)dstLen, "%d", digits);
        return;
    }
    if (lfo->mode == MIA_LFO_MS) {
        snprintf(dst, (size_t)dstLen, "%d ms", lfo->ms);
        return;
    }
    if (lfo->barsQ < 16) {
        if (lfo->barsQ == 1)
            snprintf(dst, (size_t)dstLen, "1/64 bar");
        else if (lfo->barsQ == 2)
            snprintf(dst, (size_t)dstLen, "1/32 bar");
        else if (lfo->barsQ == 4)
            snprintf(dst, (size_t)dstLen, "1/16 bar");
        else if (lfo->barsQ == 8)
            snprintf(dst, (size_t)dstLen, "1/8 bar");
        else
            snprintf(dst, (size_t)dstLen, "%d/64 bar", lfo->barsQ);
        return;
    }
    if ((lfo->barsQ % 16) != 0) {
        snprintf(dst, (size_t)dstLen, "%d/64 bar", lfo->barsQ);
        return;
    }
    whole = (int)lfo->barsQ / 64;
    frac = ((int)lfo->barsQ / 16) % 4;
    if (whole <= 0)
        snprintf(dst, (size_t)dstLen, "%d/4 bar", frac < 1 ? 1 : frac);
    else if (frac == 0)
        snprintf(dst, (size_t)dstLen, "%d %s", whole, whole == 1 ? "bar" : "bars");
    else
        snprintf(dst, (size_t)dstLen, "%d %d/4 bar", whole, frac);
}

static void describe_lfo(App *a, char *dst, int dstLen)
{
    MiaLfo *lfo;
    char rate[24];

    char who[8];

    lfo = cur_lfo(a);
    clamp_lfo(lfo);
    rate_text(rate, (int)sizeof rate, lfo, a->digits >= 0 && a->col == 3, a->digits);
    if (track_is_lfo(lfo->track)) {
        track_text(who, (int)sizeof who, lfo->track);
        snprintf(dst, (size_t)dstLen, "lfo %d  %s  %s  depth %d  onto lfo %s %s",
            a->lfo + 1, shape_name(lfo->shape), rate, lfo->depth, who,
            lfo->dest == 1 ? "rate" : lfo->dest == 2 ? "shape" : "depth");
        return;
    }
    track_text(who, (int)sizeof who, lfo->track);
    snprintf(dst, (size_t)dstLen, "lfo %d  track %s  %s  %s  depth %d  onto %s",
        a->lfo + 1, who, shape_name(lfo->shape), rate,
        lfo->depth, dest_name(lfo->dest, lfo->track));
}

static void describe_ins(App *a, char *dst, int dstLen)
{
    MiaChannel *ch;
    const char *filt;
    const char *side;
    char pan[8];
    int poly;
    int g;

    ch = &a->song.ch[a->ch];
    filt = "off";
    if (ch->instFilt == 1)
        filt = "low pass";
    else if (ch->instFilt == 2)
        filt = "high pass";
    side = "off";
    if (ch->scRole == MIA_SC_MASTER)
        side = "master";
    else if (ch->scRole == MIA_SC_SLAVE)
        side = "slave";
    g = (int)ch->muteGroup;
    poly = 1;
    if (g >= 1 && g <= MIA_GROUPS)
        poly = (int)a->song.groupPoly[g - 1];
    mix_pan_text(pan, (int)sizeof pan, (int)ch->mixPan);
    snprintf(dst, (size_t)dstLen,
        "track %d  tune %+d  pan %s  %s %dHz  mute %d poly %d  side %s group %d duck %d",
        a->ch + 1, (int)ch->tune, pan, filt,
        (int)ch->instCut,
        g, poly, side, (int)ch->scGroup, (int)ch->scDepth);
}

static void zone_span_text(const MiaZone *z, char *dst, int n)
{
    char lo[12];
    char hi[12];

    if (!zone_filled(z)) {
        snprintf(dst, (size_t)n, "--");
        return;
    }
    note_text(lo, (int)sizeof lo, z->lo);
    if (z->lo == z->hi) {
        snprintf(dst, (size_t)n, "%s", lo);
        return;
    }
    note_text(hi, (int)sizeof hi, z->hi);
    snprintf(dst, (size_t)n, "%s-%s", lo, hi);
}

static void draw_zone_map(App *a, Screen *s, const MiaZone *zones, int x, int y0, int height)
{
    int i;
    int y;
    char span[24];
    char line[72];

    if (height < 2 || zones == 0)
        return;
    put_str(s, x, y0, "samples", -1, 0);
    y = y0 + 1;
    for (i = 0; i < MIA_ZONES && (y - y0) < height; i++) {
        const MiaZone *z;
        const char *kind;

        z = &zones[i];
        zone_span_text(z, span, (int)sizeof span);
        kind = "";
        if (zone_filled(z))
            kind = (z->lo == z->hi) ? "drum" : "keys";
        if (zone_filled(z))
            snprintf(line, sizeof line, "%2d %-12s %-14.14s %s",
                i + 1, span, z->fileName[0] ? z->fileName : "sample", kind);
        else
            snprintf(line, sizeof line, "%2d  --", i + 1);
        if (i == a->zone)
            put_str(s, x, y, line, 0, (int)strlen(line));
        else
            put_str(s, x, y, line, -1, 0);
        y++;
    }
}

static void draw_ins(App *a, Screen *s, int y0, int height)
{
    MiaChannel *ch;
    char line[96];
    char val[24];
    const char *label[INS_N];
    int i;
    int y;
    int g;
    int poly;

    ch = &a->song.ch[a->ch];
    g = (int)ch->muteGroup;
    poly = 1;
    if (g >= 1 && g <= MIA_GROUPS)
        poly = (int)a->song.groupPoly[g - 1];
    label[0] = "track";
    label[1] = "tune";
    label[2] = "pan";
    label[3] = "filter";
    label[4] = "cutoff";
    label[5] = "mute group";
    label[6] = "polyphony";
    label[7] = "side chain";
    label[8] = "side group";
    label[9] = "duck";
    label[10] = "voices";
    label[11] = "attack";
    label[12] = "decay";
    label[13] = "sustain";
    label[14] = "release";
    y = y0;
    for (i = 0; i < INS_N && (y - y0) < height; i++) {
        int show;

        show = 0;
        if (a->digits >= 0 && a->col == i)
            show = a->digits;
        if (i == 0)
            snprintf(val, sizeof val, "%d", a->ch + 1);
        else if (i == 1)
            snprintf(val, sizeof val, "%+d", a->digits >= 0 && a->col == 1
                ? ((ch->tune < 0) ? -show : show) : (int)ch->tune);
        else if (i == 2) {
            if (a->digits >= 0 && a->col == 2)
                mix_pan_typing(val, (int)sizeof val, show, (int)ch->mixPan);
            else
                mix_pan_text(val, (int)sizeof val, (int)ch->mixPan);
        }
        else if (i == 3)
            snprintf(val, sizeof val, "%s",
                ch->instFilt == 1 ? "low pass" : ch->instFilt == 2 ? "high pass" : "off");
        else if (i == 4)
            snprintf(val, sizeof val, "%d", a->digits >= 0 && a->col == 4 ? show
                : (int)ch->instCut);
        else if (i == 5)
            snprintf(val, sizeof val, "%s",
                (a->digits >= 0 && a->col == 5) ? "" : (g == 0 ? "off" : ""));
        else if (i == 6)
            snprintf(val, sizeof val, "%d", a->digits >= 0 && a->col == 6 ? show : poly);
        else if (i == 7)
            snprintf(val, sizeof val, "%s",
                ch->scRole == MIA_SC_MASTER ? "master" : ch->scRole == MIA_SC_SLAVE ? "slave" : "off");
        else if (i == 8)
            snprintf(val, sizeof val, "%s", ch->scGroup == 0 && !(a->digits >= 0 && a->col == 8) ? "off" : "");
        else if (i == 9)
            snprintf(val, sizeof val, "%d", a->digits >= 0 && a->col == 9 ? show : (int)ch->scDepth);
        else if (i == 10)
            snprintf(val, sizeof val, "%d", a->digits >= 0 && a->col == 10 ? show
                : (ch->voices < 1 ? 1 : (int)ch->voices));
        else if (i == 11)
            snprintf(val, sizeof val, "%d", a->digits >= 0 && a->col == 11 ? show : (int)ch->adsrA);
        else if (i == 12)
            snprintf(val, sizeof val, "%d", a->digits >= 0 && a->col == 12 ? show : (int)ch->adsrD);
        else if (i == 13)
            snprintf(val, sizeof val, "%d", a->digits >= 0 && a->col == 13 ? show : (int)ch->adsrS);
        else
            snprintf(val, sizeof val, "%d", a->digits >= 0 && a->col == 14 ? show : (int)ch->adsrR);
        if (i == 5 && !(a->digits >= 0 && a->col == 5) && g != 0)
            snprintf(val, sizeof val, "%d", g);
        if (i == 5 && a->digits >= 0 && a->col == 5)
            snprintf(val, sizeof val, "%d", show);
        if (i == 8 && (ch->scGroup != 0 || (a->digits >= 0 && a->col == 8)))
            snprintf(val, sizeof val, "%d", a->digits >= 0 && a->col == 8 ? show : (int)ch->scGroup);
        snprintf(line, sizeof line, "%-12s %s", label[i], val);
        put_str(s, 0, y, line, i == a->col ? 13 : -1, i == a->col ? 12 : 0);
        y++;
    }
    if ((y - y0) < height)
        put_str(s, 0, y++, "A plays. [ ] slot.", -1, 0);
    if ((y - y0) < height)
        put_str(s, 0, y, "; ' low key. : \" high.", -1, 0);
    if (s->cols >= 78)
        draw_zone_map(a, s, map_zones(a), 36, y0, height);
}

static void draw_scene(App *a, Screen *s, int y0, int height)
{
    int top;
    int n;
    int y;
    int c;
    char line[96];

    put_str(s, 0, y0, "sc   1   2   3   4   5   6   7   8  bpm", -1, 0);
    if (height < 2)
        return;
    top = a->row - (height - 2);
    if (top < 0)
        top = 0;
    if (a->row < top)
        top = a->row;
    y = y0 + 1;
    for (n = top; n < MIA_SCENES && (y - y0) < height; n++) {
        int hx;
        int hw;
        int bpm;

        bpm = (int)(a->song.sceneTempo[n] / 100U);
        if (n == a->row && a->col >= MIA_CHANNELS && a->digits >= 0)
            bpm = a->digits;
        snprintf(line, sizeof line, "%2d  %2d  %2d  %2d  %2d  %2d  %2d  %2d  %2d  %3d",
            n + 1,
            (int)a->song.scenePat[n][0] + 1, (int)a->song.scenePat[n][1] + 1,
            (int)a->song.scenePat[n][2] + 1, (int)a->song.scenePat[n][3] + 1,
            (int)a->song.scenePat[n][4] + 1, (int)a->song.scenePat[n][5] + 1,
            (int)a->song.scenePat[n][6] + 1, (int)a->song.scenePat[n][7] + 1,
            bpm);
        hx = -1;
        hw = 2;
        c = a->col;
        if (c < 0)
            c = 0;
        if (c >= MIA_CHANNELS) {
            hx = 36;
            hw = 3;
        } else if (n == a->row)
            hx = 4 + c * 4;
        if (n != a->row)
            hx = -1;
        put_str(s, 0, y, line, hx, n == a->row ? hw : 0);
        y++;
    }
}

static const char *page_name(const App *a)
{
    static const char *chName[MIA_CHANNELS] = {
        "1 CH1", "2 CH2", "3 CH3", "4 CH4",
        "5 CH5", "6 CH6", "7 CH7", "8 CH8"
    };

    if (on_lfo(a))
        return "LFO";
    if (on_env(a))
        return "ENV";
    if (on_jam(a))
        return "JAM";
    if (on_mix(a))
        return "MIX";
    if (on_help(a))
        return "HELP";
    if (on_set(a))
        return "SET";
    if (on_ins(a))
        return "INS";
    if (on_scene(a))
        return "SCENE";
    if (on_wav(a))
        return "WAV";
    if (on_kit(a))
        return "KIT";
    if (on_chain(a))
        return "CHAIN";
    if (a->page >= 0 && a->page < MIA_CHANNELS)
        return chName[a->page];
    return chName[0];
}

static void refresh_clock(App *a)
{
    a->sync = (a->jamOn && a->extClock) ? 1 : 0;
    a->tempo = a->clock.tempo_x100;
    a->meter = a->clock.beats_per_bar;
    if (a->meter < 1)
        a->meter = 4;
    a->running = a->clock.running ? 1 : 0;
    a->nudgeUs = a->clock.nudge_us;
    a->mb = jam_predict(&a->clock, app_now());
}

static void put_at(Screen *s, int x, int y, char ch, int rev)
{
    if (s->ch == NULL || x < 0 || y < 0 || x >= s->cols || y >= s->rows)
        return;
    if (ch == 0)
        ch = ' ';
    s->ch[y * s->cols + x] = ch;
    s->rev[y * s->cols + x] = rev ? 1 : 0;
}

static void put_fit(Screen *s, int x, int y, const char *str, int max)
{
    int i;

    if (max < 0)
        max = 0;
    for (i = 0; str[i] != 0 && i < max; i++)
        put_at(s, x + i, y, str[i], 0);
}

static int side_page(const App *a)
{
    return on_seq(a) || on_scene(a) || on_chain(a) || on_kit(a) || on_ins(a);
}

static void draw_cross(App *a, Screen *s, int x, int y)
{
    int up;
    int down;
    int left;
    int right;
    char line[24];
    const char *cur;
    int hx;

    neighbor_pages(a, &up, &down, &left, &right);
    cur = map_name(a->page);
    snprintf(line, sizeof line, "      %-5s", map_name(up));
    put_str(s, x, y, line, -1, 0);
    snprintf(line, sizeof line, "%-5s [%-5s] %-5s", map_name(left), cur, map_name(right));
    hx = 6;
    put_str(s, x, y + 1, line, hx, 7);
    snprintf(line, sizeof line, "      %-5s", map_name(down));
    put_str(s, x, y + 2, line, -1, 0);
}

/* The map's column, with octave, tempo, and the old jam readout under it. */
static void draw_status(App *a, Screen *s, int x, int y, int height)
{
    char line[32];
    int row;
    int ms;
    int neg;

    if (height < 3)
        return;
    draw_cross(a, s, x, y);
    if (!side_page(a) || height < 10)
        return;
    row = y + 4;
    put_str(s, x, row, "oct", -1, 0);
    snprintf(line, sizeof line, " %d ", a->keyOct);
    put_str(s, x + 4, row, line, a->knob == 9 ? 0 : -1, a->knob == 9 ? 3 : 0);
    row++;
    if (row >= y + height)
        return;
    {
        const char *name;

        name = mia_inst_name(scene_kit(a, a->ch)->instrument);
        snprintf(line, sizeof line, "sound %s", name);
        put_str(s, x, row, line, a->knob == 8 ? 6 : -1, a->knob == 8 ? (int)strlen(name) : 0);
    }
    row++;
    if (row >= y + height)
        return;
    {
        char num[8];

        if (a->knob == 0 && a->digits >= 0)
            unit_text(num, (int)sizeof num, a->digits);
        else
            unit_text(num, (int)sizeof num, unit_of((int)a->song.master));
        snprintf(line, sizeof line, "vol %s", num);
    }
    put_str(s, x, row, line, a->knob == 0 ? 4 : -1, a->knob == 0 ? 4 : 0);
    row++;
    if (row >= y + height)
        return;
    if (a->knob == 1 && a->digits >= 0)
        snprintf(line, sizeof line, "BPM %3d", a->digits);
    else
        snprintf(line, sizeof line, "BPM %3d", (int)(a->tempo / 100U));
    put_str(s, x, row, line, a->knob == 1 ? 4 : -1, a->knob == 1 ? 3 : 0);
    row++;
    if (row >= y + height)
        return;
    if (a->knob == 2 && a->digits >= 0)
        snprintf(line, sizeof line, "slide %4dms", a->digits);
    else
        snprintf(line, sizeof line, "slide %4dms", (int)a->song.slideMs);
    put_str(s, x, row, line, a->knob == 2 ? 6 : -1, a->knob == 2 ? 6 : 0);
    row++;
    if (row >= y + height)
        return;
    if (a->knob == 3 && a->digits >= 0)
        snprintf(line, sizeof line, "scene %2d", a->digits);
    else
        snprintf(line, sizeof line, "scene %2d", a->scene + 1);
    put_str(s, x, row, line, a->knob == 3 ? 6 : -1, a->knob == 3 ? 2 : 0);
    row++;
    if (!a->jamOn)
        snprintf(line, sizeof line, "jam OFF");
    else if (a->sync)
        snprintf(line, sizeof line, "jam SYNC");
    else
        snprintf(line, sizeof line, "jam LOCAL");
    if (row < y + height)
        put_str(s, x, row, line, a->knob == 7 ? 0 : -1, a->knob == 7 ? 9 : 0);
    row++;
    snprintf(line, sizeof line, "meter %u", a->meter);
    if (row < y + height)
        put_str(s, x, row, line, a->knob == 5 ? 6 : -1, a->knob == 5 ? 2 : 0);
    row++;
    ms = (int)(a->nudgeUs / 1000L);
    neg = ms < 0;
    if (neg)
        ms = -ms;
    snprintf(line, sizeof line, "nudge %s%d", neg ? "-" : "+", ms);
    if (row < y + height)
        put_str(s, x, row, line, a->knob == 6 ? 6 : -1, a->knob == 6 ? 6 : 0);
    row++;
    if (row < y + height)
        put_str(s, x, row, a->running ? "RUN" : "STOP", -1, 0);
    row += 2;
    if (on_seq(a) && cm_slot(a->col) >= 0 && row + 4 < y + height) {
        put_str(s, x, row++, "commands", -1, 0);
        put_str(s, x, row++, "P probability", -1, 0);
        put_str(s, x, row++, "S swing", -1, 0);
        put_str(s, x, row++, "D slide", -1, 0);
        put_str(s, x, row++, "B bpm", -1, 0);
    }
    row += 2;
    /* A terminal cell is about twice as tall as it is wide, so 8 by 4
       reads as a square. It sits under the readout instead of inside it. */
    if ((on_seq(a) || on_ins(a)) && a->ch >= 0 && a->ch < MIA_CHANNELS) {
        MiaChannel *flagCh;

        flagCh = &a->song.ch[a->ch];
        if (flagCh->solo && row + 3 < y + height) {
            put_str(s, x, row, "        ", 0, 8);
            row++;
            put_str(s, x, row, "  SOLO  ", 0, 8);
            row++;
            put_str(s, x, row, "        ", 0, 8);
            row++;
            put_str(s, x, row, "        ", 0, 8);
            row++;
        }
        if (flagCh->mute && row + 3 < y + height) {
            put_str(s, x, row, "        ", 0, 8);
            row++;
            put_str(s, x, row, "  MUTE  ", 0, 8);
            row++;
            put_str(s, x, row, "        ", 0, 8);
            row++;
            put_str(s, x, row, "        ", 0, 8);
            row++;
        }
    }
    if (a->playKeys && row + 3 < y + height) {
        put_str(s, x, row, "        ", 0, 8);
        row++;
        put_str(s, x, row, "  Piano ", 0, 8);
        row++;
        put_str(s, x, row, "        ", 0, 8);
        row++;
        put_str(s, x, row, "        ", 0, 8);
    }
}

static void put_str(Screen *s, int x, int y, const char *str, int hx, int hw)
{
    int i;

    for (i = 0; str[i] != 0; i++) {
        int rev;

        rev = (hw > 0 && i >= hx && i < hx + hw);
        put_at(s, x + i, y, str[i], rev);
    }
}

static void copy_width(char *dst, int at, int width, const char *src)
{
    int i;

    for (i = 0; i < width && src[i] != 0; i++)
        dst[at + i] = src[i];
}

static void follow_play(App *a)
{
    MiaChannel *ch;
    int heard;
    int play;
    int top;
    unsigned long step;

    if (!view_follows(a))
        return;
    ch = &a->song.ch[a->ch];
    if (ch->editPat != ch->playPat)
        return;
    heard = (int)ch->pat[ch->playPat].length;
    if (heard < 1)
        heard = 1;
    if (heard > MIA_MAX_ROWS)
        heard = MIA_MAX_ROWS;
    step = mia_step_of(a->mb, ch->divIndex);
    play = (int)mia_heard_row(ch, step);
    if (play < 0 || play >= heard)
        return;
    top = play < 16 ? 0 : play - 15;
    if (a->visible > 0 && play >= top + a->visible)
        top = play - a->visible + 1;
    if (a->visible > 0 && top > heard - a->visible)
        top = heard - a->visible;
    if (top < 0)
        top = 0;
    /* The playhead still owns the window. Only the cursor's pattern
       row changes, so its highlight stays on the same screen line. */
    hold_screen_cursor(a, top);
}

static void draw_seq(App *a, Screen *s, int y0, int height)
{
    int length;
    int last;
    int play;
    int shown;
    int r;
    int y;
    char title[160];
    char line[128];

    MiaChannel *ch;
    char extra[48];

    ch = &a->song.ch[a->ch];
    follow_play(a);
    length = edit_of(a)->length;
    if (length < 1)
        length = 1;
    if (a->row >= length)
        a->row = length - 1;
    if (a->row < 0)
        a->row = 0;
    last = a->top + a->visible - 1;
    if (last >= length)
        last = length - 1;
    if (last < a->top)
        last = a->top;
    char instLabel[48];

    if (scene_kit(a, a->ch)->instrument == MIA_TABLE)
        snprintf(instLabel, sizeof instLabel, "table %s",
            mia_wt_name(scene_kit(a, a->ch)->wtIndex));
    else
        snprintf(instLabel, sizeof instLabel, "%s",
            mia_inst_name(scene_kit(a, a->ch)->instrument));
    extra[0] = 0;
    if (ch->nextPat < MIA_PATTERNS && ch->nextPat != ch->playPat)
        snprintf(extra, sizeof extra, "  play %d next %d", (int)ch->playPat + 1, (int)ch->nextPat + 1);
    else if (ch->editPat != ch->playPat)
        snprintf(extra, sizeof extra, "  play %d", (int)ch->playPat + 1);
    snprintf(title, sizeof title, "channel %d  %s  %s  pat %d%s  %d steps   pitch %s   rows %d-%d%s",
        a->ch + 1, instLabel,
        mia_div_name(ch->divIndex), (int)ch->editPat + 1, extra, length,
        ch->hzMode ? "Hz" : "notes", a->top, last,
        ch->solo ? "  SOLO" : "");
    {
        int hx;
        int hw;
        const char *name;

        hx = -1;
        hw = 0;
        if (a->knob == 8) {
            name = mia_inst_name(scene_kit(a, a->ch)->instrument);
            hx = 11;
            hw = (int)strlen(name);
        }
        put_str(s, 1, y0, title, hx, hw);
    }
    if (height < 3)
        return;
    put_str(s, 5, y0 + 2, kHead, -1, 0);
    play = -1;
    if (ch->editPat == ch->playPat) {
        unsigned long step;
        int heard;

        heard = (int)ch->pat[ch->playPat].length;
        if (heard < 1)
            heard = 1;
        if (heard > MIA_MAX_ROWS)
            heard = MIA_MAX_ROWS;
        step = mia_step_of(a->mb, ch->divIndex);
        play = (int)mia_heard_row(ch, step);
        if (play < 0 || play >= heard)
            play = -1;
    }
    y = y0 + 3;
    shown = 0;
    r = a->top;
    while (shown < a->visible && r < MIA_MAX_ROWS && (y - y0) < height) {
        int col;
        int hx;
        int hw;
        char cell[16];

        memset(line, ' ', 110);
        line[110] = 0;
        {
            int mark;
            int lo;
            int hi;

            mark = ' ';
            if (ch->loopOn && ch->loopPat == ch->editPat) {
                lo = (int)ch->loopLo;
                hi = (int)ch->loopHi;
                if (lo > hi) {
                    int t;

                    t = lo;
                    lo = hi;
                    hi = t;
                }
                if (r == lo && r == hi)
                    mark = '*';
                else if (r == lo)
                    mark = '{';
                else if (r == hi)
                    mark = '}';
                else if (r > lo && r < hi)
                    mark = '|';
            }
            snprintf(cell, sizeof cell, "%3d%c%c", r, mark, (play == r) ? '>' : ' ');
        }
        memcpy(line, cell, 5);
        hx = -1;
        hw = 0;
        if (r < length) {
            for (col = 0; col < ICOL; col++) {
                cell_text(a, cell, (int)sizeof cell, a->ch, r, col);
                copy_width(line, 5 + kAt[col], kW[col], cell);
            }
            if (a->visual && r >= range_lo(a) && r <= range_hi(a)) {
                hx = 0;
                hw = 5 + kAt[ICOL - 1] + kW[ICOL - 1];
            } else if (play == r) {
                hx = 0;
                hw = 5 + kAt[ICOL - 1] + kW[ICOL - 1];
            } else if (a->knob < 0 && r == a->row) {
                hx = 5 + kAt[a->col];
                hw = kW[a->col];
            }
        }
        put_str(s, 0, y, line, hx, hw);
        if (play == r && a->knob < 0 && r == a->row && r < length && a->col >= 0 && a->col < ICOL) {
            int i;
            int cx;
            int cw;

            cx = 5 + kAt[a->col];
            cw = kW[a->col];
            for (i = 0; i < cw; i++)
                put_at(s, cx + i, y, line[cx + i], 0);
        }
        y++;
        r++;
        shown++;
    }
}

static void draw_lfo(App *a, Screen *s, int y0, int height)
{
    int n;
    int y;
    int listH;
    int top;
    static const int at[8] = {4, 9, 19, 26, 42, 49, 59, 65};
    static const int w[8] = {3, 8, 4, 14, 5, 8, 4, 5};

    put_str(s, 0, y0, "#   tr   shape     clock   rate            depth  onto      who   param", -1, 0);
    listH = height - 1;
    if (listH < 1)
        return;
    top = a->lfoTop;
    if (a->lfo < top)
        top = a->lfo;
    if (a->lfo >= top + listH)
        top = a->lfo - listH + 1;
    if (top < 0)
        top = 0;
    a->lfoTop = top;
    y = y0 + 1;
    for (n = top; n < MIA_LFOS && (y - y0) < height; n++) {
        MiaLfo *lfo;
        char rate[24];
        char depth[8];
        char who[8];
        char onto[12];
        char param[8];
        char line[120];
        int typingRate;
        int typingDepth;
        int hx;

        lfo = &a->song.lfo[n];
        clamp_lfo(lfo);
        typingRate = (a->digits >= 0 && n == a->lfo && a->col == 3);
        typingDepth = (a->digits >= 0 && n == a->lfo && a->col == 4);
        rate_text(rate, (int)sizeof rate, lfo, typingRate, a->digits);
        if (typingDepth)
            snprintf(depth, sizeof depth, "%d", a->digits);
        else
            snprintf(depth, sizeof depth, "%d", lfo->depth);
        if (track_is_lfo(lfo->track)) {
            track_text(who, (int)sizeof who, lfo->track);
            snprintf(param, sizeof param, "%s",
                lfo->dest == 1 ? "rate" : lfo->dest == 2 ? "shape" : "depth");
            snprintf(line, sizeof line, "%2d  %-3s  %-8s  %-4s   %-14s  %-5s  %-8s  %-4s  %s",
                n + 1, "-", shape_name(lfo->shape),
                lfo->mode == MIA_LFO_MS ? "ms" : "bars",
                rate, depth, "lfo", who, param);
        } else {
            track_text(who, (int)sizeof who, lfo->track);
            snprintf(onto, sizeof onto, "%s", dest_name(lfo->dest, 0));
            snprintf(line, sizeof line, "%2d  %-3s  %-8s  %-4s   %-14s  %-5s  %-8s",
                n + 1, who, shape_name(lfo->shape),
                lfo->mode == MIA_LFO_MS ? "ms" : "bars",
                rate, depth, onto);
        }
        hx = -1;
        if (n == a->lfo) {
            int col;

            col = a->col;
            if (col < 0)
                col = 0;
            if (col > 7)
                col = 7;
            hx = at[col];
            put_str(s, 0, y, line, hx, w[col]);
        } else {
            put_str(s, 0, y, line, -1, 0);
        }
        y++;
    }
}

static void describe_env(App *a, char *dst, int dstLen)
{
    MiaEnv *env;
    char sus[16];

    env = cur_env(a);
    clamp_env(env);
    snprintf(sus, sizeof sus, "%dms", env->relMs);
    snprintf(dst, (size_t)dstLen,
        "env %d  track %d  attack %dms  release %s  depth %d  onto %s",
        a->env + 1, env->track + 1, env->atkMs, sus, env->depth,
        dest_name(env->dest, 0));
}

static void draw_env(App *a, Screen *s, int y0, int height)
{
    int n;
    int y;
    int listH;
    int top;
    static const int at[5] = {4, 9, 18, 28, 36};
    static const int w[5] = {3, 6, 8, 6, 8};

    put_str(s, 0, y0, "#   tr   attack    release   depth  onto", -1, 0);
    listH = height - 1;
    if (listH < 1)
        return;
    top = a->envTop;
    if (a->env < top)
        top = a->env;
    if (a->env >= top + listH)
        top = a->env - listH + 1;
    if (top < 0)
        top = 0;
    a->envTop = top;
    y = y0 + 1;
    for (n = top; n < MIA_ENVS && (y - y0) < height; n++) {
        MiaEnv *env;
        char atk[12];
        char sus[12];
        char depth[8];
        char line[80];
        int hx;
        int col;

        env = &a->song.env[n];
        clamp_env(env);
        if (a->digits >= 0 && n == a->env && a->col == 1)
            snprintf(atk, sizeof atk, "%d", a->digits);
        else
            snprintf(atk, sizeof atk, "%dms", env->atkMs);
        if (a->digits >= 0 && n == a->env && a->col == 2)
            snprintf(sus, sizeof sus, "%d", a->digits);
        else
            snprintf(sus, sizeof sus, "%dms", env->relMs);
        if (a->digits >= 0 && n == a->env && a->col == 3)
            snprintf(depth, sizeof depth, "%d", a->digits);
        else
            snprintf(depth, sizeof depth, "%d", env->depth);
        snprintf(line, sizeof line, "%2d  %-4d  %-8s  %-8s  %-5s  %s",
            n + 1, env->track + 1, atk, sus, depth, dest_name(env->dest, 0));
        hx = -1;
        if (n == a->env) {
            col = a->col;
            if (col < 0)
                col = 0;
            if (col > 4)
                col = 4;
            hx = at[col];
            put_str(s, 0, y, line, hx, w[col]);
        } else {
            put_str(s, 0, y, line, -1, 0);
        }
        y++;
    }
}

static void draw_mix(App *a, Screen *s, int y0, int height)
{
    int i;
    int y;

    put_str(s, 0, y0, "ch  sound   vol   pan", -1, 0);
    y = y0 + 1;
    for (i = 0; i < MIA_CHANNELS && (y - y0) < height; i++) {
        int vol;
        int pan;
        char panText[8];
        char line[128];
        int hx;
        int hw;

        vol = a->song.ch[i].mixVol;
        pan = a->song.ch[i].mixPan;
        if (a->digits >= 0 && a->row == i && a->col == 1)
            mix_pan_typing(panText, (int)sizeof panText, a->digits, pan);
        else
            mix_pan_text(panText, (int)sizeof panText, pan);
        if (a->digits >= 0 && a->row == i && a->col != 1)
            vol = a->digits;
        snprintf(line, sizeof line, "%d   %-6s  %3d   %-4s%s",
            i + 1, mia_inst_name(a->song.ch[i].instrument),
            vol, panText, a->song.ch[i].mute ? "  M" : "");
        hx = -1;
        hw = 0;
        if (a->row == i) {
            if (a->col == 1) {
                hx = 18;
                hw = 4;
            } else {
                hx = 12;
                hw = 3;
            }
        }
        put_str(s, 0, y, line, hx, hw);
        y++;
    }
    if ((y - y0) < height)
        put_str(s, 0, y++, "Volume is the channel fader. Pan 0 is center. L and R are the ends.", -1, 0);
    if ((y - y0) < height)
        put_str(s, 0, y++, "Option-up and option-down change by 1. Option-left and option-right change by 10.", -1, 0);
    if ((y - y0) < height)
        put_str(s, 0, y, "m blocks new notes on that channel. A note already playing keeps going.", -1, 0);
}

static void draw_jam(App *a, Screen *s, int y0, int height)
{
    char line[80];
    int y;
    int ms;
    int neg;
    const char *rows[8];
    int i;
    int n;

    y = y0;
    if (!a->jamOn)
        snprintf(line, sizeof line, "jam sync   OFF");
    else if (a->sync)
        snprintf(line, sizeof line, "jam sync   ON    SYNC");
    else
        snprintf(line, sizeof line, "jam sync   ON    LOCAL");
    if ((y - y0) < height)
        put_str(s, 0, y++, line, -1, 0);
    snprintf(line, sizeof line, "tempo      %u.%02u bpm", a->tempo / 100U, a->tempo % 100U);
    if ((y - y0) < height)
        put_str(s, 0, y++, line, a->col == 0 ? 11 : -1, a->col == 0 ? 8 : 0);
    snprintf(line, sizeof line, "meter      %u", a->meter);
    if ((y - y0) < height)
        put_str(s, 0, y++, line, a->col == 1 ? 11 : -1, a->col == 1 ? 2 : 0);
    ms = (int)(a->nudgeUs / 1000L);
    neg = ms < 0;
    if (neg)
        ms = -ms;
    snprintf(line, sizeof line, "nudge      %s%d ms", neg ? "-" : "+", ms);
    if ((y - y0) < height)
        put_str(s, 0, y++, line, a->col == 2 ? 11 : -1, a->col == 2 ? 8 : 0);
    snprintf(line, sizeof line, "transport  %s", a->running ? "RUN" : "STOP");
    if ((y - y0) < height)
        put_str(s, 0, y++, line, -1, 0);
    rows[0] = "";
    rows[1] = "Jam Sync starts off. Return turns it on and off.";
    rows[2] = "Off uses the local clock. On follows Jam Sync when it is open.";
    rows[3] = "Left and right pick tempo, meter, or nudge.";
    rows[4] = "Option-up and option-down move by 1. Option-left and option-right move by 10.";
    rows[5] = "Space starts and stops the local clock. Positive nudge plays later.";
    rows[6] = "While the line says SYNC, Jam Sync owns tempo, meter, and start.";
    rows[7] = NULL;
    n = 7;
    for (i = 0; i < n && (y - y0) < height; i++) {
        if (rows[i][0] != 0)
            put_str(s, 0, y, rows[i], -1, 0);
        y++;
    }
}

struct HelpRow {
    const char *key;
    const char *what;
};

static const struct HelpRow *help_at(int i);

static int help_count(void)
{
    int n;

    n = 0;
    while (help_at(n) != NULL)
        n++;
    return n;
}

static const struct HelpRow *help_at(int i)
{
    static const struct HelpRow rows[] = {
        {"i j k l", "move"},
        {"arrows", "move"},
        {"shift-i j k l", "jump 10"},
        {"shift-arrows", "jump 10"},
        {"shift-r", "top"},
        {"shift-b", "bottom"},
        {"1-8", "that track"},
        {"tab", "next track"},
        {"shift-tab", "previous track"},
        {"ctrl-i j k l", "change page"},
        {"ctrl-arrows", "change page"},
        {"ctrl-1-8", "that track"},
        {"ctrl-9", "scene"},
        {"ctrl-0", "chain"},
        {"w", "lfos"},
        {"e", "envelopes"},
        {"g", "kit"},
        {"n", "chain"},
        {"`", "help"},
        {"~", "settings"},
        {"escape", "close"},
        {"up down", "scroll this list"},
        {"space", "play or pause"},
        {"ctrl-space", "play from the cursor"},
        {"shift-space", "play from the top"},
        {"f", "follow the playhead"},
        {"return", "edit the cell"},
        {"return", "launch the scene"},
        {"digits", "type a number"},
        {"option-up", "up 1"},
        {"option-down", "down 1"},
        {"option-left", "big step down"},
        {"option-right", "big step up"},
        {"option-i", "insert a row"},
        {"ctrl-option-up", "up 10 rows"},
        {"ctrl-option-down", "down 10 rows"},
        {"p", "piano"},
        {"r", "rest, in piano"},
        {"r", "redo"},
        {"z x", "octave, in piano"},
        {"_ +", "octave"},
        {"a s d f g h j", "white keys"},
        {"w e t y u", "black keys"},
        {"p s d b", "prob, swing, slide, bpm"},
        {"v", "select rows"},
        {"ctrl-a", "select all rows"},
        {"l", "loop the selection"},
        {"c, ctrl-c", "copy"},
        {"ctrl-v", "paste"},
        {"ctrl-shift-c", "copy the value"},
        {"ctrl-shift-v", "paste the value"},
        {"delete", "clear the cell"},
        {"shift-delete", "clear the line"},
        {"option-c", "clear the pattern"},
        {"u", "undo"},
        {"-", "remove a row"},
        {"=", "add a row"},
        {", .", "scene at the end, from the top"},
        {"< >", "scene from the top"},
        {"0 9", "pattern at the end"},
        {"[ ]", "division or sample slot"},
        {"s", "solo"},
        {"m", "mute"},
        {"h", "hold"},
        {"z", "notes or hz"},
        {"x", "clear the sample"},
        {"o", "load a sample"},
        {"a", "play the sample"},
        {"; '", "pattern at the end"},
        {": \"", "pattern next step"},
        {"ctrl-n", "new project"},
        {"ctrl-o", "open"},
        {"ctrl-s", "save"},
        {"ctrl-q", "quit"},
        {"ctrl-e", "export wav"},
        {NULL, NULL}
    };

    if (i < 0)
        return NULL;
    return rows[i].key == NULL ? NULL : &rows[i];
}

static void draw_set(App *a, Screen *s, int y0, int height)
{
    char line[80];
    int hw;

    (void)height;
    put_str(s, 1, y0, "Project Settings", -1, 0);
    snprintf(line, sizeof line, "Follow playhead    %s", a->followPlay ? "on" : "off");
    hw = a->followPlay ? 2 : 3;
    put_str(s, 1, y0 + 2, line, 19, hw);
    put_str(s, 1, y0 + 4, "Press escape to close this page.", -1, 0);
}

static void draw_help(App *a, Screen *s, int y0, int height)
{
    char line[96];
    int i;
    int y;
    int n;
    const struct HelpRow *row;

    snprintf(line, sizeof line, "%-16s  %s", "key", "what");
    put_str(s, 1, y0, line, 0, (int)strlen(line));
    n = help_count();
    if (a->helpTop > n - 1)
        a->helpTop = n - 1;
    if (a->helpTop < 0)
        a->helpTop = 0;
    y = y0 + 1;
    for (i = a->helpTop; i < n && (y - y0) < height; i++) {
        row = help_at(i);
        snprintf(line, sizeof line, "%-16s  %s", row->key, row->what);
        put_str(s, 1, y, line, -1, 0);
        y++;
    }
}

static void draw_ask(const App *a, Screen *s)
{
    char line[48];
    const char *msg[2];
    int w;
    int x;
    int y;
    int i;
    int n;

    if (!a->askNew)
        return;
    msg[0] = "are you sure?";
    msg[1] = "press y to accept";
    w = 24;
    if (s->cols < w || s->rows < 4)
        return;
    x = (s->cols - w) / 2;
    y = (s->rows - 4) / 2;
    memset(line, '-', (size_t)w);
    line[0] = '+';
    line[w - 1] = '+';
    line[w] = 0;
    put_str(s, x, y, line, 0, w);
    for (i = 0; i < 2; i++) {
        memset(line, ' ', (size_t)w);
        line[0] = '|';
        line[w - 1] = '|';
        line[w] = 0;
        n = (int)strlen(msg[i]);
        if (n > w - 4)
            n = w - 4;
        memcpy(line + 2, msg[i], (size_t)n);
        put_str(s, x, y + 1 + i, line, 0, w);
    }
    memset(line, '-', (size_t)w);
    line[0] = '+';
    line[w - 1] = '+';
    line[w] = 0;
    put_str(s, x, y + 3, line, 0, w);
}

static void draw_pick(App *a, Screen *s, int y0, int height)
{
    char line[PATH_MAX + 64];
    int y;
    int listH;
    int i;
    int row;

    if (a->pick.mode == PICK_SAVE)
        snprintf(line, sizeof line, "Save   %s", a->pick.dir);
    else if (a->pick.mode == PICK_WAV)
        snprintf(line, sizeof line, "Load wav   %s", a->pick.dir);
    else if (a->pick.mode == PICK_DIR)
        snprintf(line, sizeof line, "Export folder   %s", a->pick.dir);
    else
        snprintf(line, sizeof line, "Open   %s", a->pick.dir);
    put_str(s, 0, y0, line, -1, 0);
    y = y0 + 1;
    if (a->pick.mode == PICK_SAVE && (y - y0) < height) {
        int hx;
        int hw;

        snprintf(line, sizeof line, "name   %s", a->pick.text);
        hx = -1;
        hw = 0;
        if (a->pick.focusName) {
            if (a->pick.editing) {
                int caret;
                int n;

                n = (int)strlen(a->pick.text);
                caret = a->pick.caret;
                if (n < 1)
                    n = 1;
                if (caret < 0)
                    caret = 0;
                if (caret > n - 1)
                    caret = n - 1;
                if (wav_cursor_on(a)) {
                    hx = 7 + caret;
                    hw = 1;
                }
            } else {
                hx = 7;
                hw = (int)strlen(a->pick.text);
                if (hw < 1)
                    hw = 1;
            }
        }
        put_str(s, 0, y, line, hx, hw);
        y++;
    }
    if (a->pick.mode == PICK_DIR && (y - y0) < height) {
        snprintf(line, sizeof line, "this folder");
        put_str(s, 0, y, line, a->pick.focusName ? 0 : -1, a->pick.focusName ? 11 : 0);
        y++;
    }
    listH = height - (y - y0);
    if (listH < 1)
        return;
    if (a->pick.sel < a->pick.top)
        a->pick.top = a->pick.sel;
    if (a->pick.sel >= a->pick.top + listH)
        a->pick.top = a->pick.sel - listH + 1;
    if (a->pick.top < 0)
        a->pick.top = 0;
    for (i = 0; i < listH; i++) {
        row = a->pick.top + i;
        if (row >= a->pick.count)
            break;
        snprintf(line, sizeof line, "%s%s", a->pick.ents[row].name,
            a->pick.ents[row].dir ? "/" : "");
        put_str(s, 2, y + i, line, -1, 0);
        if (row == a->pick.sel && !a->pick.focusName)
            put_str(s, 2, y + i, line, 0, (int)strlen(line));
    }
}

static void layout(App *a, const Screen *s)
{
    int h;
    int vis;

    h = s->rows - 5;
    if (h < 4)
        h = 4;
    vis = h - 3;
    if (vis < 1)
        vis = 1;
    if (vis > 48)
        vis = 48;
    a->visible = vis;
    if (on_seq(a))
        reveal(a);
}

static void fx_text(char *dst, int n, const App *a, int row)
{
    const MiaKit *kit;

    kit = scene_kit(a, a->kit);
    if (a->digits >= 0 && a->kitRow == row) {
        snprintf(dst, (size_t)n, "%d", a->digits);
        return;
    }
    if (row == KIT_CHO)
        snprintf(dst, (size_t)n, "%s", kit->choOn ? "on" : "off");
    else if (row == KIT_DELAY)
        snprintf(dst, (size_t)n, "%d", (int)kit->choDelay);
    else if (row == KIT_DEPTH)
        snprintf(dst, (size_t)n, "%d", (int)kit->choDepth);
    else if (row == KIT_SPEED)
        snprintf(dst, (size_t)n, "%d", (int)kit->choSpeed);
    else if (row == KIT_MIX)
        snprintf(dst, (size_t)n, "%d", (int)kit->choMix);
    else if (row == KIT_FB)
        snprintf(dst, (size_t)n, "%d", (int)kit->choFb);
    else if (row == KIT_WIDTH)
        snprintf(dst, (size_t)n, "%d", (int)kit->choWidth);
    else if (row == KIT_DLY)
        snprintf(dst, (size_t)n, "%s", kit->dlyOn ? "on" : "off");
    else if (row == KIT_DLY_MS)
        snprintf(dst, (size_t)n, "%d ms", (int)kit->dlyMs);
    else if (row == KIT_DLY_FB)
        snprintf(dst, (size_t)n, "%d", (int)kit->dlyFb);
    else
        snprintf(dst, (size_t)n, "%d", (int)kit->dlyMix);
}

static void draw_side_box(App *a, Screen *s, int x, int y0, int height,
    const char *edge, const int *rows, const char **names, int n)
{
    char line[24];
    char val[16];
    int i;
    int y;

    y = y0;
    if (y < y0 + height)
        put_str(s, x, y, edge, -1, 0);
    y++;
    for (i = 0; i < n; i++) {
        fx_text(val, (int)sizeof val, a, rows[i]);
        snprintf(line, sizeof line, "| %-8s %7s |", names[i], val);
        if (y < y0 + height)
            put_str(s, x, y, line, a->kitRow == rows[i] ? 11 : -1,
                a->kitRow == rows[i] ? 7 : 0);
        y++;
    }
    if (y < y0 + height)
        put_str(s, x, y, "+------------------+", -1, 0);
}

static void draw_fx(App *a, Screen *s, int x, int y0, int height)
{
    static const int chorusRow[7] = {
        KIT_CHO, KIT_DELAY, KIT_DEPTH, KIT_SPEED, KIT_MIX, KIT_FB, KIT_WIDTH
    };
    static const char *chorusName[7] = {
        "on", "delay", "depth", "speed", "mix", "feedback", "width"
    };
    static const int delayRow[4] = {
        KIT_DLY, KIT_DLY_MS, KIT_DLY_FB, KIT_DLY_MIX
    };
    static const char *delayName[4] = {
        "on", "time", "feedback", "mix"
    };

    if (height < 1 || a->kit < 0 || a->kit >= MIA_KITS)
        return;
    draw_side_box(a, s, x, y0, height, "+-- chorus --------+",
        chorusRow, chorusName, 7);
    draw_side_box(a, s, x, y0 + 10, height - 10, "+-- delay ---------+",
        delayRow, delayName, 4);
}

static void box_edge(char *dst, const char *title)
{
    int i;
    int t;

    dst[0] = '+';
    if (title == NULL || title[0] == 0) {
        for (i = 1; i < 39; i++)
            dst[i] = '-';
        dst[39] = '+';
        dst[40] = 0;
        return;
    }
    dst[1] = '-';
    dst[2] = '-';
    dst[3] = ' ';
    t = 0;
    while (title[t] != 0 && t < 32) {
        dst[4 + t] = title[t];
        t++;
    }
    dst[4 + t] = ' ';
    t++;
    for (i = 4 + t; i < 39; i++)
        dst[i] = '-';
    dst[39] = '+';
    dst[40] = 0;
}

static void box_row(char *dst, const char *label, const char *val)
{
    char shown[28];
    int i;

    for (i = 0; i < 27 && val[i] != 0; i++)
        shown[i] = val[i];
    shown[i] = 0;
    snprintf(dst, 48, "| %-8s %-27s |", label, shown);
}

static const char *loaded_sample(const App *a, const MiaKit *kit)
{
    if (kit->sample != NULL && kit->fileName[0] != 0)
        return kit->fileName;
    if (a->kit >= 0 && a->kit < MIA_CHANNELS) {
        const MiaChannel *ch;

        ch = &a->song.ch[a->kit];
        if (ch->sample != NULL && ch->fileName[0] != 0)
            return ch->fileName;
    }
    return "none";
}

static void draw_machine(App *a, Screen *s, int x, int y0, int height)
{
    MiaKit *kit;
    char line[48];
    char val[40];
    int inst;
    int y;
    int i;
    int n;
    int row;
    const char *label;

    if (height < 3 || a->kit < 0 || a->kit >= MIA_KITS)
        return;
    kit = scene_kit(a, a->kit);
    inst = (int)kit->instrument;
    n = machine_len(inst);
    if (n < 1)
        return;
    y = y0;
    box_edge(line, mia_inst_name(inst));
    if (y < y0 + height)
        put_str(s, x, y, line, -1, 0);
    y++;
    if (inst == MIA_WAV) {
        box_row(line, "sample", loaded_sample(a, kit));
        if (y < y0 + height)
            put_str(s, x, y, line, -1, 0);
        y++;
    }
    for (i = 0; i < n && y < y0 + height; i++) {
        row = machine_from_index(inst, i);
        label = "";
        val[0] = 0;
        if (row == KIT_ROOT) {
            label = "root";
            note_text(val, (int)sizeof val, kit->wavRoot ? kit->wavRoot : 60);
        } else if (row == KIT_LOOP0) {
            label = "start";
            snprintf(val, sizeof val, "%d.%02d%%",
                (int)kit->wavLoopLo / 100, (int)kit->wavLoopLo % 100);
        } else if (row == KIT_LOOP1) {
            label = "end";
            if (kit->wavLoopHi <= kit->wavLoopLo)
                snprintf(val, sizeof val, "off");
            else
                snprintf(val, sizeof val, "%d.%02d%%",
                    (int)kit->wavLoopHi / 100, (int)kit->wavLoopHi % 100);
        } else if (row == KIT_FADE) {
            label = "fade";
            snprintf(val, sizeof val, "%d ms", (int)kit->wavFade);
        } else if (row == KIT_SHAPE) {
            label = "shape";
            snprintf(val, sizeof val, "%s", mia_wt_name(kit->wtIndex));
        }
        box_row(line, label, val);
        if (y < y0 + height) {
            int hw;

            hw = (int)strlen(val);
            if (hw > 27)
                hw = 27;
            put_str(s, x, y, line, a->kitRow == row ? 11 : -1,
                a->kitRow == row ? hw : 0);
        }
        y++;
    }
    if (y < y0 + height) {
        box_edge(line, NULL);
        put_str(s, x, y, line, -1, 0);
    }
}

static void draw_kit(App *a, Screen *s, int y0, int height)
{
    MiaKit *kit;
    MiaChannel *ch;
    char line[120];
    int top;
    int row;
    int y;
    int g;
    int poly;

    if (a->kit < 0 || a->kit >= MIA_KITS)
        a->kit = 0;
    kit = scene_kit(a, a->kit);
    ch = kit_channel(a);
    g = (int)ch->muteGroup;
    poly = (g >= 1 && g <= 8) ? (int)a->song.groupPoly[g - 1] : 0;
    if (a->kitRow < 0 && a->digits >= 0)
        snprintf(line, sizeof line, "scene %d  kit %d", app_scene(a) + 1, a->digits);
    else
        snprintf(line, sizeof line, "scene %d  kit %d", app_scene(a) + 1, a->kit + 1);
    if (a->kitRow < 0) {
        int kn;

        kn = (a->digits >= 0) ? a->digits : a->kit + 1;
        put_str(s, 0, y0, line, 4, kn >= 10 ? 2 : 1);
    } else
        put_str(s, 0, y0, line, -1, 0);
    if (height < 2)
        return;
    if (kit_machine(a->kitRow) && machine_index(kit_inst(a), a->kitRow) < 0)
        a->kitRow = 0;
    if (a->kitRow < 0 || kit_fx(a->kitRow) || kit_machine(a->kitRow))
        top = 0;
    else {
        int yUsed;

        top = 0;
        /* Blank lines between groups take a row, so keep the cursor on screen.
           Chorus, delay, and the machine box are drawn beside this list. */
        for (;;) {
            int r;

            yUsed = 2;
            for (r = top; r < a->kitRow; r++) {
                if (kit_fx(r) || kit_machine(r))
                    continue;
                if (r == KIT_LFO0 || r == KIT_ENV0)
                    yUsed++;
                yUsed++;
            }
            if (yUsed < height || top >= a->kitRow)
                break;
            top++;
        }
    }
    y = y0 + 2;
    for (row = top; row < KIT_ROWS && (y - y0) < height; row++) {
        int on;
        int hx;
        int hw;

        if (kit_fx(row) || kit_machine(row))
            continue;
        if ((row == KIT_LFO0 || row == KIT_ENV0) && (y - y0) + 1 < height) {
            y++;
            if ((y - y0) >= height)
                break;
        }
        on = row == a->kitRow;
        hx = 12;
        hw = 8;
        if (row == 0) {
            if (kit->instrument == MIA_TABLE)
                snprintf(line, sizeof line, "sound       table  %s", mia_wt_name(kit->wtIndex));
            else
                snprintf(line, sizeof line, "sound       %s", mia_inst_name(kit->instrument));
        } else if (row == KIT_SHAPE)
            snprintf(line, sizeof line, "shape       %s", mia_wt_name(kit->wtIndex));
        else if (row == KIT_DELAY)
            snprintf(line, sizeof line, "delay       %d", (int)kit->choDelay);
        else if (row == KIT_DEPTH)
            snprintf(line, sizeof line, "depth       %d", (int)kit->choDepth);
        else if (row == KIT_SPEED)
            snprintf(line, sizeof line, "speed       %d", (int)kit->choSpeed);
        else if (row == KIT_MIX)
            snprintf(line, sizeof line, "mix         %d", (int)kit->choMix);
        else if (row == KIT_FB)
            snprintf(line, sizeof line, "feedback    %d", (int)kit->choFb);
        else if (row == KIT_WIDTH)
            snprintf(line, sizeof line, "width       %d", (int)kit->choWidth);
        else if (row == 1) {
            char num[8];

            if (a->digits >= 0 && on)
                unit_text(num, (int)sizeof num, a->digits);
            else
                unit_text(num, (int)sizeof num, unit_of((int)ch->mixVol));
            snprintf(line, sizeof line, "amplitude   %s", num);
        } else if (row == 2)
            snprintf(line, sizeof line, "tune        %+d", (int)kit->tune);
        else if (row == 3) {
            char num[8];

            if (a->digits >= 0 && on)
                mix_pan_typing(num, (int)sizeof num, a->digits, (int)ch->mixPan);
            else
                mix_pan_text(num, (int)sizeof num, (int)ch->mixPan);
            snprintf(line, sizeof line, "pan         %s", num);
        }
        else if (row == 4)
            snprintf(line, sizeof line, "filter      %s",
                kit->filt == 1 ? "low pass" : kit->filt == 2 ? "high pass" : "off");
        else if (row == 5)
            snprintf(line, sizeof line, "cutoff      %d", (int)kit->cut);
        else if (row == 6)
            snprintf(line, sizeof line, "mute group  %s", g == 0 ? "off" : "");
        else if (row == 7)
            snprintf(line, sizeof line, "polyphony   %d", poly);
        else if (row == 8)
            snprintf(line, sizeof line, "side chain  %s",
                ch->scRole == MIA_SC_MASTER ? "master"
                : ch->scRole == MIA_SC_SLAVE ? "slave" : "off");
        else if (row == 9)
            snprintf(line, sizeof line, "side group  %s", ch->scGroup == 0 ? "off" : "");
        else if (row == 10)
            snprintf(line, sizeof line, "duck        %d", (int)ch->scDepth);
        else if (row == 11)
            snprintf(line, sizeof line, "voices      %d", kit->voices < 1 ? 1 : (int)kit->voices);
        else if (row == 12)
            snprintf(line, sizeof line, "attack      %d", (int)kit->adsrA);
        else if (row == 13)
            snprintf(line, sizeof line, "decay       %d", (int)kit->adsrD);
        else if (row == 14)
            snprintf(line, sizeof line, "sustain     %d", (int)kit->adsrS);
        else if (row == 15)
            snprintf(line, sizeof line, "release     %d", (int)kit->adsrR);
        else if (row == KIT_ROOT) {
            char note[8];

            note_text(note, (int)sizeof note, kit->wavRoot ? kit->wavRoot : 60);
            snprintf(line, sizeof line, "root        %s", note);
        } else if (row == KIT_LOOP0)
            snprintf(line, sizeof line, "loop start  %d.%02d%%",
                (int)kit->wavLoopLo / 100, (int)kit->wavLoopLo % 100);
        else if (row == KIT_LOOP1) {
            if (kit->wavLoopHi <= kit->wavLoopLo)
                snprintf(line, sizeof line, "loop end    off");
            else
                snprintf(line, sizeof line, "loop end    %d.%02d%%",
                    (int)kit->wavLoopHi / 100, (int)kit->wavLoopHi % 100);
        } else if (row == KIT_FADE)
            snprintf(line, sizeof line, "crossfade   %d ms", (int)kit->wavFade);
        else if (row < KIT_ENV0) {
            MiaLfo *lfo;
            char rate[24];

            lfo = &kit->lfo[row - KIT_LFO0];
            rate_text(rate, (int)sizeof rate, lfo, 0, 0);
            snprintf(line, sizeof line, "LFO %2d  %-6s %-4s %-8s %3d  %s",
                row - KIT_LFO0 + 1, shape_name(lfo->shape),
                lfo->mode == MIA_LFO_MS ? "ms" : "bar", rate,
                (int)lfo->depth, dest_name(lfo->dest, 0));
            if (on) {
                if (a->kitCol <= 0)
                    hx = 8;
                else if (a->kitCol == 1)
                    hx = 15;
                else if (a->kitCol == 2)
                    hx = 20;
                else if (a->kitCol == 3)
                    hx = 29;
                else
                    hx = 34;
            }
        } else {
            MiaEnv *env;
            int ei;

            ei = row - KIT_ENV0;
            env = &kit->env[ei];
            snprintf(line, sizeof line,
                "ENV %d  %-9s depth %3d  A %5d  D %5d  S %3d  R %5d",
                ei + 1, dest_name(env->dest, 0), (int)env->depth,
                (int)env->atkMs, (int)env->decMs, (int)env->susLvl, (int)env->relMs);
            if (env_aims_lfo(env->dest)) {
                int n;

                n = (int)strlen(line);
                snprintf(line + n, sizeof line - (size_t)n, "  lfo %d",
                    (int)kit->envLfo[ei] + 1);
            }
            if (on) {
                if (a->kitCol <= 0) {
                    hx = 7;
                    hw = 9;
                } else if (a->kitCol == 1) {
                    hx = 23;
                    hw = 3;
                } else if (a->kitCol == 2) {
                    hx = 30;
                    hw = 5;
                } else if (a->kitCol == 3) {
                    hx = 39;
                    hw = 5;
                } else if (a->kitCol == 4) {
                    hx = 48;
                    hw = 3;
                } else if (a->kitCol == 5) {
                    hx = 55;
                    hw = 5;
                } else if (env_aims_lfo(env->dest)) {
                    hx = 66;
                    hw = 2;
                } else {
                    hx = 7;
                    hw = 9;
                }
            }
        }
        if (row == 6 && g >= 1) {
            int n;

            n = (int)strlen(line);
            snprintf(line + n, sizeof line - (size_t)n, "%d", g);
        }
        if (row == 9 && ch->scGroup >= 1) {
            int n;

            n = (int)strlen(line);
            snprintf(line + n, sizeof line - (size_t)n, "%d", (int)ch->scGroup);
        }
        if (a->digits >= 0 && on && row < KIT_LFO0
                && row != 0 && row != 1 && row != 4 && row != 8) {
            char num[16];
            int i;

            snprintf(num, sizeof num, "%d", a->digits);
            for (i = 0; num[i] != 0 && 12 + i < (int)sizeof line - 1; i++)
                line[12 + i] = num[i];
            line[12 + i] = 0;
        }
        if (row < KIT_LFO0) {
            hw = (int)strlen(line) - hx;
            if (hw < 1)
                hw = 1;
        }
        if ((int)strlen(line) > KIT_LIST_W)
            line[KIT_LIST_W] = 0;
        if (on && hx + hw > KIT_LIST_W)
            hw = KIT_LIST_W - hx;
        if (on && hw < 1)
            hw = 1;
        put_str(s, 0, y, line, on ? hx : -1, on ? hw : 0);
        y++;
    }
    draw_machine(a, s, KIT_LIST_W, y0 + 2, height - 2);
    if (machine_box_lines((int)kit->instrument) > 0)
        draw_fx(a, s, KIT_LIST_W + 40, y0 + 2, height - 2);
    else
        draw_fx(a, s, KIT_LIST_W, y0 + 2, height - 2);
}

static int wav_cursor_on(const App *a)
{
    (void)a;
    return ((app_now() / 500000ULL) & 1ULL) == 0ULL;
}

static void draw_wav(App *a, Screen *s, int y0, int height)
{
    char line[PATH_MAX + 32];
    char shown[48];
    long frames;
    long seconds;
    int y;
    const char *label[5];
    const char *val;
    char num[16];
    int i;
    const char *dir;

    if (height < 1)
        return;
    label[0] = "scene";
    label[1] = "loops";
    label[2] = "tail";
    label[3] = "dir";
    label[4] = "file";
    put_str(s, 0, y0, "export the scene to a wav", -1, 0);
    y = y0 + 2;
    for (i = 0; i < 5 && (y - y0) < height; i++) {
        if (i == 0) {
            if (a->digits >= 0 && a->row == 0)
                snprintf(num, sizeof num, "%d", a->digits);
            else
                snprintf(num, sizeof num, "%d", a->wavScene + 1);
            val = num;
        } else if (i == 1) {
            if (a->digits >= 0 && a->row == 1)
                snprintf(num, sizeof num, "%d", a->digits);
            else
                snprintf(num, sizeof num, "%d", a->wavLoops);
            val = num;
        } else if (i == 2) {
            if (a->digits >= 0 && a->row == 2)
                snprintf(num, sizeof num, "%d", a->digits);
            else
                snprintf(num, sizeof num, "%d s", a->wavTail);
            val = num;
        } else if (i == 3) {
            dir = a->wavDir[0] ? a->wavDir : ".";
            if (strlen(dir) > 40)
                snprintf(shown, sizeof shown, "...%s", dir + strlen(dir) - 37);
            else
                snprintf(shown, sizeof shown, "%s", dir);
            val = shown;
        } else {
            snprintf(shown, sizeof shown, "%s", a->wavName[0] ? a->wavName : "wav-export.wav");
            val = shown;
        }
        snprintf(line, sizeof line, "%-8s %s", label[i], val);
        if (i == a->row && a->field && i != 3) {
            int caret;
            int vlen;

            vlen = (int)strlen(val);
            caret = a->wavCaret;
            if (vlen < 1)
                vlen = 1;
            if (caret < 0)
                caret = 0;
            if (caret > vlen - 1)
                caret = vlen - 1;
            if (wav_cursor_on(a))
                put_str(s, 0, y, line, 9 + caret, 1);
            else
                put_str(s, 0, y, line, -1, 0);
        } else {
            int hw;

            hw = (int)strlen(val);
            if (hw < 1)
                hw = 1;
            put_str(s, 0, y, line, i == a->row ? 9 : -1, i == a->row ? hw : 0);
        }
        y++;
    }
    frames = wav_play_frames(a) + (long)a->wavTail * 44100L;
    seconds = (frames + 22050L) / 44100L;
    if (y - y0 < height) {
        y++;
        snprintf(line, sizeof line, "44100 Hz   16-bit stereo   %ld s", seconds);
        put_str(s, 0, y, line, -1, 0);
        y++;
    }
    if (y - y0 < height) {
        put_str(s, 0, y, "escape leaves   return edits   return again leaves   ctrl-e writes", -1, 0);
        y++;
    }
    if (a->wavPct >= 0 && (y - y0) < height) {
        snprintf(line, sizeof line, "writing %d%%", a->wavPct);
        put_str(s, 0, y, line, -1, 0);
    }
}

static void draw_chain(App *a, Screen *s, int y0, int height)
{
    MiaChannel *ch;
    int n;
    int y;
    char line[64];

    ch = &a->song.ch[a->ch];
    put_str(s, 0, y0, "line   pattern   times", -1, 0);
    y = y0 + 1;
    for (n = 0; n < MIA_CHAIN && (y - y0) < height; n++) {
        int hx;
        MiaChainLine *linev;

        linev = &ch->chain[n];
        if (linev->times == 0)
            snprintf(line, sizeof line, "%2d     --        --", n + 1);
        else
            snprintf(line, sizeof line, "%2d     %2d        %2d",
                n + 1, (int)linev->pat + 1, (int)linev->times);
        hx = -1;
        if (n == a->row)
            hx = (a->col == 0) ? 7 : 17;
        put_str(s, 0, y, line, hx, n == a->row ? 2 : 0);
        y++;
    }
}

void app_draw(App *app, Screen *screen)
{
    char line[240];
    unsigned long bar;
    unsigned long beat;
    int y0;
    int height;
    int yDesc;
    int yHint;
    int yKeys;
    unsigned long long now;

    if (app == NULL || screen == NULL || screen->ch == NULL)
        return;
    screen_clear(screen);
    refresh_clock(app);
    layout(app, screen);
    if (on_help(app)) {
        put_str(screen, 1, 0, "Press escape to leave.", -1, 0);
        draw_help(app, screen, 1, screen->rows - 1);
        draw_ask(app, screen);
        return;
    }
    mia_bar_beat(app->mb, app->meter, &bar, &beat);
    {
        int pat;
        int sc;

        pat = (int)app->song.ch[app->ch].editPat + 1;
        sc = app->scene + 1;
        if (app->sync)
            snprintf(line, sizeof line,
                "MIA SEQ 1  %s  scene %d  pat %d   SYNC %u.%02u bpm   meter %u   %s   bar %lu  beat %lu",
                page_name(app), sc, pat, app->tempo / 100U, app->tempo % 100U, app->meter,
                app->running ? "RUN" : "STOP", bar, beat);
        else
            snprintf(line, sizeof line,
                "MIA SEQ 1  %s  scene %d  pat %d   LOCAL %u.%02u bpm   meter %u   %s   bar %lu  beat %lu",
                page_name(app), sc, pat, app->tempo / 100U, app->tempo % 100U, app->meter,
                app->running ? "RUN" : "STOP", bar, beat);
    }
    if (app->soundErr != 0) {
        size_t n;

        n = strlen(line);
        snprintf(line + n, sizeof line - n, "   SOUND %d", app->soundErr);
    }
    put_str(screen, 1, 0, line, -1, 0);

    yDesc = screen->rows - 3;
    yHint = screen->rows - 2;
    yKeys = screen->rows - 1;
    y0 = 2;
    height = yDesc - y0;
    if (height < 1)
        height = 1;
    if (app->wtOn)
        draw_wt(app, screen, y0, height);
    else if (app->pick.on)
        draw_pick(app, screen, y0, height);
    else if (on_help(app))
        draw_help(app, screen, y0, height);
    else if (on_set(app))
        draw_set(app, screen, y0, height);
    else if (on_env(app))
        draw_env(app, screen, y0, height);
    else if (on_lfo(app))
        draw_lfo(app, screen, y0, height);
    else if (on_mix(app))
        draw_mix(app, screen, y0, height);
    else if (on_jam(app))
        draw_jam(app, screen, y0, height);
    else if (on_ins(app))
        draw_ins(app, screen, y0, height);
    else if (on_kit(app))
        draw_kit(app, screen, y0, height);
    else if (on_chain(app))
        draw_chain(app, screen, y0, height);
    else if (on_wav(app))
        draw_wav(app, screen, y0, height);
    else if (on_scene(app))
        draw_scene(app, screen, y0, height);
    else
        draw_seq(app, screen, y0, height);

    if (screen->cols >= 120 && y0 + 3 < yDesc)
        draw_status(app, screen, screen->cols - 22, y0, yDesc - y0);

    if (yDesc > 1) {
        if (app->wtOn)
            snprintf(line, sizeof line, "delay, depth, and speed move the taps. mix, feedback, and width shape them.");
        else if (on_env(app))
            describe_env(app, line, (int)sizeof line);
        else if (on_lfo(app))
            describe_lfo(app, line, (int)sizeof line);
        else if (on_ins(app))
            describe_ins(app, line, (int)sizeof line);
        else if (on_kit(app))
            snprintf(line, sizeof line,
                "kit %d  pan 0 is center, L and R the ends. the box beside the list follows the sound.",
                app->kit + 1);
        else if (on_chain(app))
            snprintf(line, sizeof line, "chain line %d  times 0 ends the list and it returns to line 1",
                app->row + 1);
        else if (on_scene(app)) {
            int row;
            int bpm;

            row = app->row;
            if (row < 0)
                row = 0;
            if (row >= MIA_SCENES)
                row = MIA_SCENES - 1;
            bpm = (int)(app->song.sceneTempo[row] / 100U);
            snprintf(line, sizeof line,
                "scene %d  bpm %d  return queues it. the bpm changes with the scene",
                row + 1, bpm);
        }
        else if (on_wav(app))
            snprintf(line, sizeof line,
                "scene %d  %d loops  tail %ds  return writes %s",
                app->wavScene + 1, app->wavLoops, app->wavTail,
                app->wavName[0] ? app->wavName : "wav-export.wav");
        else if (on_set(app))
            line[0] = 0;
        else if (on_seq(app))
            line[0] = 0;
        else
            describe(app, line, (int)sizeof line);
        put_fit(screen, 0, yDesc, line, screen->cols >= 120 ? screen->cols : screen->cols - 22);
    }
    if (yHint > 1) {
        now = app_now();
        if (app->hintText[0] != 0 && now < app->hintUntil)
            snprintf(line, sizeof line, "%s", app->hintText);
        else
            line[0] = 0;
        put_fit(screen, 0, yHint, line, screen->cols >= 120 ? screen->cols : screen->cols - 22);
    }
    if (yKeys > 1) {
        if (app->wtOn)
            snprintf(line, sizeof line, "esc closes   return keeps the cycle   letters narrow the list");
        else if (app->pick.on && app->pick.mode == PICK_SAVE)
            snprintf(line, sizeof line, "return edits the name   return again leaves   ctrl-s writes");
        else if (app->pick.on && app->pick.mode == PICK_DIR)
            snprintf(line, sizeof line, "i k move   j leaves   l enters   return uses this folder");
        else if (app->pick.on && app->pick.mode == PICK_WAV)
            snprintf(line, sizeof line, "i k move   j leaves   l enters   return loads   a plays");
        else if (app->pick.on)
            snprintf(line, sizeof line, "i k move   j leaves   l enters   return opens");
        else if (on_wav(app))
            snprintf(line, sizeof line, "escape leaves   return edits   return again leaves   ctrl-e writes");
        else if (on_set(app))
            line[0] = 0;
        else
            snprintf(line, sizeof line, "IJKL navigation  SHIFT jumps 10  RETURN edits");
        put_fit(screen, 0, yKeys, line, screen->cols >= 120 ? screen->cols : screen->cols - 22);
    }
    if (screen->cols < 120 && screen->cols >= 64 && yDesc > 1)
        draw_status(app, screen, screen->cols - 22, yDesc, screen->rows - yDesc);
    draw_ask(app, screen);
}

void app_audio_fill(App *app, short *interleaved, int frames)
{
    MiaClockPos pos;
    unsigned int tempo;
    unsigned int meter;
    int running;
    long nudge;
    unsigned long anchorMb;
    unsigned long long anchorUs;
    unsigned long long now;

    if (app == NULL || interleaved == NULL || frames < 1)
        return;
    /* A callback that blocks for a long time makes macOS drop the queue.
       Wait a few milliseconds so a key does not punch a hole, then give
       up with silence if the lock is still held. */
    {
        int tries;

        tries = 0;
        while (pthread_mutex_trylock(&app->mu) != 0) {
            if (tries >= 40) {
                memset(interleaved, 0, (size_t)frames * 4u);
                return;
            }
            usleep(200);
            tries++;
        }
    }
    now = app_now();
    anchorMb = app->clock.anchor_mb;
    anchorUs = app->clock.anchor_us;
    tempo = app->clock.tempo_x100;
    meter = app->clock.beats_per_bar;
    running = app->clock.running;
    nudge = app->clock.nudge_us;
    mia_clock_from_anchor(&pos, anchorMb, anchorUs, now, tempo, nudge, running);
    app->engine.tempoLock = (app->jamOn && app->extClock) ? 1 : 0;
    mia_render(&app->engine, interleaved, frames, &pos, tempo, meter, running);
    if (app->engine.tempoLatch != 0 && !app->engine.tempoLock) {
        jam_set_tempo(&app->clock, app->engine.tempoLatch, now);
        app->engine.tempoLatch = 0;
    }
    pthread_mutex_unlock(&app->mu);
}

void app_set_sound_error(App *app, int err)
{
    if (app != NULL)
        app->soundErr = err;
}

void app_on_paint(App *app, void (*fn)(void *), void *arg)
{
    if (app == NULL)
        return;
    app->paint = fn;
    app->paintArg = arg;
}

int app_quit(const App *app)
{
    if (app == NULL)
        return 1;
    return app->quit;
}

App *app_new(void)
{
    App *a;

    time_init();
    a = (App *)calloc(1, sizeof *a);
    if (a == NULL)
        return NULL;
    if (pthread_mutex_init(&a->mu, NULL) != 0) {
        free(a);
        return NULL;
    }
    mia_song_init(&a->song);
    a->noise = (short *)malloc(sizeof(short) * (size_t)MIA_NOISE_FRAMES);
    if (a->noise != NULL)
        mia_make_noise(a->noise, MIA_NOISE_FRAMES);
    mia_engine_init(&a->engine, &a->song, a->noise);
    jam_init(&a->clock, 1);
    jam_set_tempo(&a->clock, a->song.tempo, app_now());
    jam_reanchor(&a->clock, 0, app_now());
    a->digits = -1;
    a->knob = -1;
    a->keyOct = 4;
    a->field = 0;
    a->followPlay = 0;
    a->wavLoops = 1;
    a->wavTail = 6;
    a->wavPct = -1;
    default_folder(a->wavDir, sizeof a->wavDir);
    default_folder(a->projDir, sizeof a->projDir);
    snprintf(a->wavName, sizeof a->wavName, "wav-export.wav");
    a->visible = 16;
    a->meter = 4;
    a->tempo = a->clock.tempo_x100;
    return a;
}

void app_free(App *app)
{
    if (app == NULL)
        return;
    hist_clear(app->undoHist, &app->undoN);
    hist_clear(app->redoHist, &app->redoN);
    release_samples(&app->song);
    free(app->hearPcm);
    free(app->noise);
    pthread_mutex_destroy(&app->mu);
    free(app);
}

void screen_open(Screen *screen, int cols, int rows)
{
    size_t n;

    if (screen == NULL)
        return;
    if (cols < 1)
        cols = 1;
    if (rows < 1)
        rows = 1;
    n = (size_t)cols * (size_t)rows;
    screen->cols = cols;
    screen->rows = rows;
    screen->ch = (char *)malloc(n);
    screen->rev = (unsigned char *)malloc(n);
    if (screen->ch == NULL || screen->rev == NULL) {
        free(screen->ch);
        free(screen->rev);
        screen->ch = NULL;
        screen->rev = NULL;
        return;
    }
    screen_clear(screen);
}

void screen_close(Screen *screen)
{
    if (screen == NULL)
        return;
    free(screen->ch);
    free(screen->rev);
    screen->ch = NULL;
    screen->rev = NULL;
    screen->cols = 0;
    screen->rows = 0;
}

void screen_clear(Screen *screen)
{
    int i;
    int n;

    if (screen == NULL || screen->ch == NULL || screen->rev == NULL)
        return;
    n = screen->cols * screen->rows;
    for (i = 0; i < n; i++) {
        screen->ch[i] = ' ';
        screen->rev[i] = 0;
    }
}

char screen_at(const Screen *screen, int x, int y)
{
    if (screen == NULL || screen->ch == NULL)
        return ' ';
    if (x < 0 || y < 0 || x >= screen->cols || y >= screen->rows)
        return ' ';
    return screen->ch[y * screen->cols + x];
}

int screen_rev(const Screen *screen, int x, int y)
{
    if (screen == NULL || screen->rev == NULL)
        return 0;
    if (x < 0 || y < 0 || x >= screen->cols || y >= screen->rows)
        return 0;
    return screen->rev[y * screen->cols + x] ? 1 : 0;
}

void screen_row(const Screen *screen, int y, char *dst, int dstLen)
{
    int x;
    int n;

    if (dst == NULL || dstLen < 1)
        return;
    dst[0] = 0;
    if (screen == NULL || screen->ch == NULL || y < 0 || y >= screen->rows)
        return;
    n = screen->cols;
    if (n > dstLen - 1)
        n = dstLen - 1;
    for (x = 0; x < n; x++)
        dst[x] = screen->ch[y * screen->cols + x];
    dst[n] = 0;
}
