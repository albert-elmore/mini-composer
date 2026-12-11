/*
 * Headless checks for the terminal tracker. No curses, no audio device.
 */

#include "ui.h"
#include "engine.h"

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

static void expect_sample_roundtrip(void)
{
    MiaSong *song;
    MiaSong *back;
    short trackPcm[4];
    short kitPcm[3];
    short stereoPcm[4];
    short kitStereo[4];
    short *got[MIA_CHANNELS];
    unsigned char *buf;
    unsigned long frames[MIA_CHANNELS];
    unsigned char chans[MIA_CHANNELS];
    long need;
    char err[80];
    int i;

    trackPcm[0] = 100;
    trackPcm[1] = 200;
    trackPcm[2] = -300;
    trackPcm[3] = 400;
    kitPcm[0] = 7;
    kitPcm[1] = 8;
    kitPcm[2] = 9;
    stereoPcm[0] = 1000;
    stereoPcm[1] = -2000;
    stereoPcm[2] = 3000;
    stereoPcm[3] = -4000;
    kitStereo[0] = 11;
    kitStereo[1] = -22;
    kitStereo[2] = 33;
    kitStereo[3] = -44;
    song = (MiaSong *)calloc(1, sizeof *song);
    back = (MiaSong *)calloc(1, sizeof *back);
    expect(song != NULL && back != NULL, "sample song", NULL);
    if (song == NULL || back == NULL) {
        free(song);
        free(back);
        return;
    }
    mia_song_init(song);
    song->ch[1].instrument = MIA_WAV;
    song->ch[1].sample = trackPcm;
    song->ch[1].sampleFrames = 4;
    song->ch[1].sampleCh = 1;
    snprintf(song->ch[1].fileName, sizeof song->ch[1].fileName, "track.wav");
    song->ch[2].instrument = MIA_WAV;
    song->ch[2].sample = stereoPcm;
    song->ch[2].sampleFrames = 2;
    song->ch[2].sampleCh = 2;
    song->kit[0][1].used = 1;
    song->kit[0][1].instrument = MIA_WAV;
    song->kit[0][3].used = 1;
    song->kit[0][3].instrument = MIA_WAV;
    song->kit[0][3].sample = kitPcm;
    song->kit[0][3].sampleFrames = 3;
    song->kit[0][3].sampleCh = 1;
    song->kit[0][3].wavRoot = 69;
    song->kit[0][3].wavLoopLo = 1000;
    song->kit[0][3].wavLoopHi = 8000;
    song->kit[0][3].wavFade = 12;
    song->kit[0][3].choOn = 1;
    song->kit[0][3].dlyOn = 1;
    song->kit[0][3].dlyMs = 320;
    song->kit[0][3].dlyFb = 40;
    song->kit[0][3].dlyMix = 200;
    snprintf(song->kit[0][3].fileName, sizeof song->kit[0][3].fileName, "kit.wav");
    song->kit[0][4].used = 1;
    song->kit[0][4].instrument = MIA_WAV;
    song->kit[0][4].sample = kitStereo;
    song->kit[0][4].sampleFrames = 2;
    song->kit[0][4].sampleCh = 2;
    snprintf(song->projectName, sizeof song->projectName, "with samples");
    song->ch[0].zone[3].lo = 24;
    song->ch[0].zone[3].hi = 24;
    song->ch[0].zone[3].root = 24;
    song->ch[0].zone[3].drum = 1;
    song->ch[0].zone[3].sample = trackPcm;
    song->ch[0].zone[3].sampleFrames = 4;
    song->ch[0].zone[3].sampleCh = 1;
    snprintf(song->ch[0].zone[3].fileName, sizeof song->ch[0].zone[3].fileName, "kick_C1.wav");
    snprintf(song->sampleDir, sizeof song->sampleDir, "/tmp/drums");
    expect(mia_note_from_name("kick_C1.wav") == 24, "note C1 in the name", NULL);
    expect(mia_note_from_name("piano_C#4.wav") == 61, "note C#4 in the name", NULL);
    expect(mia_note_from_name("snare") == 0, "no note in the name", NULL);
    need = mia_song_bytes(song);
    buf = need > 0 ? (unsigned char *)malloc((size_t)need) : NULL;
    expect(buf != NULL && mia_song_export(song, buf, need) == 0, "sample save", NULL);
    err[0] = 0;
    for (i = 0; i < MIA_CHANNELS; i++)
        got[i] = NULL;
    if (buf != NULL
            && mia_song_sample_frames(buf, need, frames, chans, err, (int)sizeof err) == 0) {
        expect(frames[1] == 4 && chans[1] == 1, "track sample length", NULL);
        expect(frames[2] == 2 && chans[2] == 2, "stereo sample length", NULL);
        got[1] = (short *)malloc(4 * sizeof(short));
        got[2] = (short *)malloc(4 * sizeof(short));
    }
    expect(buf != NULL && got[1] != NULL && got[2] != NULL
            && mia_song_import(back, buf, need, got, err, (int)sizeof err) == 0,
        err[0] ? err : "sample open", NULL);
    if (back->ch[1].sample != NULL) {
        expect(back->ch[1].sampleFrames == 4, "track frames", NULL);
        expect(back->ch[1].sample[0] == 100 && back->ch[1].sample[3] == 400,
            "track audio", NULL);
        expect(back->ch[1].sampleCh == 1, "track is mono", NULL);
        expect(strcmp(back->ch[1].fileName, "track.wav") == 0, "track name", NULL);
    }
    if (back->ch[2].sample != NULL) {
        expect(back->ch[2].sampleFrames == 2 && back->ch[2].sampleCh == 2,
            "stereo frames", NULL);
        expect(back->ch[2].sample[0] == 1000 && back->ch[2].sample[1] == -2000
                && back->ch[2].sample[2] == 3000 && back->ch[2].sample[3] == -4000,
            "stereo audio", NULL);
    }
    expect(back->kit[0][3].sampleFrames == 3 && back->kit[0][3].sampleCh == 1, "kit frames", NULL);
    expect(back->kit[0][3].sample != NULL
            && back->kit[0][3].sample[0] == 7 && back->kit[0][3].sample[2] == 9,
        "kit audio", NULL);
    expect(back->kit[0][4].sampleFrames == 2 && back->kit[0][4].sampleCh == 2
            && back->kit[0][4].sample != NULL
            && back->kit[0][4].sample[0] == 11 && back->kit[0][4].sample[1] == -22
            && back->kit[0][4].sample[3] == -44,
        "kit stereo", NULL);
    expect(back->kit[0][3].wavRoot == 69 && back->kit[0][3].wavLoopHi == 8000
            && back->kit[0][3].wavFade == 12, "kit loop", NULL);
    expect(back->kit[0][3].choOn == 1 && back->kit[0][3].dlyOn == 1
            && back->kit[0][3].dlyMs == 320 && back->kit[0][3].dlyMix == 200,
        "delay saved", NULL);
    expect(strcmp(back->projectName, "with samples") == 0, "project name", NULL);
    expect(strcmp(back->sampleDir, "/tmp/drums") == 0, "sample folder", NULL);
    expect(back->ch[0].zone[3].lo == 24 && back->ch[0].zone[3].hi == 24
            && back->ch[0].zone[3].drum == 1, "zone key", NULL);
    expect(back->ch[0].zone[3].sample != NULL && back->ch[0].zone[3].sampleFrames == 4
            && back->ch[0].zone[3].sample[0] == 100 && back->ch[0].zone[3].sample[3] == 400,
        "zone audio", NULL);
    expect(strcmp(back->ch[0].zone[3].fileName, "kick_C1.wav") == 0, "zone name", NULL);
    for (i = 0; i < MIA_CHANNELS; i++) {
        int z;

        for (z = 0; z < MIA_ZONES; z++)
            free((void *)back->ch[i].zone[z].sample);
    }
    for (i = 0; i < MIA_KITS; i++) {
        int z;

        free((void *)back->kit[0][i].sample);
        for (z = 0; z < MIA_ZONES; z++)
            free((void *)back->kit[0][i].zone[z].sample);
    }
    free(got[1]);
    free(got[2]);
    free(buf);
    free(song);
    free(back);
}

static void put_le16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 255u);
    p[1] = (unsigned char)((v >> 8) & 255u);
}

static void put_le32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 255u);
    p[1] = (unsigned char)((v >> 8) & 255u);
    p[2] = (unsigned char)((v >> 16) & 255u);
    p[3] = (unsigned char)((v >> 24) & 255u);
}

static void expect_wav_decode(void)
{
    unsigned char wav[64];
    short dst[8];
    long frames;
    int chans;
    char err[64];
    int rc;

    memset(wav, 0, sizeof wav);
    memcpy(wav, "RIFF", 4);
    memcpy(wav + 8, "WAVE", 4);
    memcpy(wav + 12, "fmt ", 4);
    put_le32(wav + 16, 16);
    put_le16(wav + 20, 1);
    put_le16(wav + 22, 2);
    put_le32(wav + 24, 44100);
    put_le32(wav + 28, 44100 * 4);
    put_le16(wav + 32, 4);
    put_le16(wav + 34, 16);
    memcpy(wav + 36, "data", 4);
    put_le32(wav + 40, 8);
    put_le16(wav + 44, 1000);
    put_le16(wav + 46, (unsigned)(-2000 & 0xFFFF));
    put_le16(wav + 48, 3000);
    put_le16(wav + 50, (unsigned)(-4000 & 0xFFFF));
    frames = 0;
    chans = 0;
    err[0] = 0;
    rc = mia_wav_decode(wav, 52, dst, 4, &frames, &chans, err, (int)sizeof err);
    expect(rc == 0 && frames == 2 && chans == 2, err[0] ? err : "stereo decode", NULL);
    expect(dst[0] == 1000 && dst[1] == -2000 && dst[2] == 3000 && dst[3] == -4000,
        "stereo samples", NULL);

    put_le16(wav + 22, 1);
    put_le32(wav + 28, 44100 * 2);
    put_le16(wav + 32, 2);
    put_le32(wav + 40, 4);
    put_le16(wav + 44, 1000);
    put_le16(wav + 46, 3000);
    rc = mia_wav_decode(wav, 48, dst, 4, &frames, &chans, err, (int)sizeof err);
    expect(rc == 0 && frames == 2 && chans == 1, "mono decode", NULL);
    expect(dst[0] == 1000 && dst[1] == 3000, "mono samples", NULL);
}

static void expect_stereo_play(void)
{
    MiaSong *song;
    MiaEngine *e;
    short pcm[128];
    short mono[64];
    short *out;
    MiaClockPos pos;
    int i;

    song = (MiaSong *)calloc(1, sizeof *song);
    e = (MiaEngine *)calloc(1, sizeof *e);
    out = (short *)calloc(64, sizeof(short));
    expect(song != NULL && e != NULL && out != NULL, "stereo engine", NULL);
    if (song == NULL || e == NULL || out == NULL) {
        free(song);
        free(e);
        free(out);
        return;
    }
    mia_song_init(song);
    for (i = 0; i < 64; i++) {
        pcm[i * 2] = 16000;
        pcm[i * 2 + 1] = -16000;
        mono[i] = 16000;
    }
    song->ch[0].instrument = MIA_WAV;
    song->ch[0].adsrA = 0;
    song->ch[0].sample = pcm;
    song->ch[0].sampleFrames = 64;
    song->ch[0].sampleCh = 2;
    song->kit[0][0].instrument = MIA_WAV;
    song->kit[0][0].adsrA = 0;
    song->kit[0][0].sample = NULL;
    mia_engine_init(e, song, NULL);
    mia_preview(e, 0, 60);
    memset(&pos, 0, sizeof pos);
    mia_render(e, out, 16, &pos, 6000, 4, 0);
    expect(out[4] > 200 && out[5] < -200, "stereo ears", NULL);

    song->ch[0].sample = mono;
    song->ch[0].sampleCh = 1;
    mia_engine_init(e, song, NULL);
    mia_preview(e, 0, 60);
    memset(&pos, 0, sizeof pos);
    memset(out, 0, 64 * sizeof(short));
    mia_render(e, out, 16, &pos, 6000, 4, 0);
    expect(out[4] > 200 && out[5] > 200, "mono reaches both ears", NULL);
    free(out);
    free(e);
    free(song);
}

/* A queued scene keeps the current mute, and the note that was already
   sounding keeps its pitch when the next pattern starts. */
static void expect_scene_overlap(void)
{
    MiaSong *song;
    MiaEngine *e;
    short *out;
    MiaClockPos pos;
    int i;
    int tail;
    int kept;

    song = (MiaSong *)calloc(1, sizeof *song);
    e = (MiaEngine *)calloc(1, sizeof *e);
    out = (short *)calloc(40000, sizeof(short));
    expect(song != NULL && e != NULL && out != NULL, "scene engine", NULL);
    if (song == NULL || e == NULL || out == NULL) {
        free(song);
        free(e);
        free(out);
        return;
    }
    mia_song_init(song);
    for (i = 0; i < MIA_CHANNELS; i++)
        song->ch[i].pat[0].length = 1;
    song->ch[0].pat[0].step[0].note = 60;
    song->ch[0].pat[0].step[0].amp = 200;
    song->ch[0].pat[0].step[0].dur = 2000;
    song->ch[0].pat[1].step[0].note = 72;
    song->ch[0].pat[1].step[0].amp = 200;
    song->ch[0].pat[1].step[0].dur = 2000;
    song->ch[0].nextPat = 1;
    song->ch[0].nextWhen = 0;
    song->ch[1].nextPat = 1;
    song->ch[1].nextWhen = 0;
    song->curScene = 1;
    song->sceneMute[1][1] = 1;
    song->sceneTempo[0] = 6000;
    song->sceneTempo[1] = 9000;
    song->tempo = 6000;
    song->kit[0][0].used = 1;
    song->kit[0][0].instrument = MIA_SINE;
    song->kit[1][0].used = 1;
    song->kit[1][0].instrument = MIA_SQUARE;
    mia_engine_init(e, song, NULL);
    e->mixWait = 1;
    e->mixWhen = 0;
    e->mixScene = 0;
    memset(&pos, 0, sizeof pos);
    mia_render(e, out, 2000, &pos, 6000, 4, 1);
    expect(e->voice[0].alive && !e->voice[0].tail, "first note is playing", NULL);
    expect(song->ch[0].playPat == 0, "pattern waits", NULL);
    expect(song->ch[1].mute == 0, "mute waits with the scene", NULL);
    expect(song->tempo == 6000, "bpm waits with the scene", NULL);
    mia_render(e, out, 20000, &pos, 6000, 4, 1);
    expect(song->ch[0].playPat == 1 && song->ch[0].editPat == 1, "pattern landed", NULL);
    expect(song->ch[1].mute == 1, "mute lands with the scene", NULL);
    expect(song->tempo == 9000 && e->tempoLatch == 9000, "bpm lands with the scene", NULL);
    expect(e->voice[0].alive && !e->voice[0].tail, "new note starts", NULL);
    expect(e->voice[0].curNoteQ8 >= 72 * 256 && e->voice[0].curNoteQ8 < 73 * 256,
        "new note is its own pitch", NULL);
    expect(e->voice[0].inst == MIA_SQUARE && e->voice[0].scene == 1,
        "new note uses the new scene", NULL);
    tail = 0;
    kept = 0;
    for (i = 0; i < MIA_POLY - 1; i++) {
        if (!e->poly[0][i].alive || !e->poly[0][i].tail)
            continue;
        tail = 1;
        if (e->poly[0][i].curNoteQ8 >= 60 * 256 && e->poly[0][i].curNoteQ8 < 61 * 256
                && e->poly[0][i].inst == MIA_SINE && e->poly[0][i].scene == 0)
            kept = 1;
    }
    expect(tail && kept, "first note overlaps on its own instrument", NULL);
    free(out);
    free(e);
    free(song);
}

/* The same pattern on two scenes still lets a monophonic note finish
   on the instrument it started with. */
static void expect_scene_bpm_file(void)
{
    MiaSong *song;
    MiaSong *back;
    unsigned char *buf;
    short *got[MIA_CHANNELS];
    unsigned long frames[MIA_CHANNELS];
    unsigned char chans[MIA_CHANNELS];
    long need;
    char err[80];
    int i;

    song = (MiaSong *)calloc(1, sizeof *song);
    back = (MiaSong *)calloc(1, sizeof *back);
    expect(song != NULL && back != NULL, "scene bpm song", NULL);
    if (song == NULL || back == NULL) {
        free(song);
        free(back);
        return;
    }
    mia_song_init(song);
    song->sceneTempo[0] = 10000;
    song->sceneTempo[2] = 14000;
    song->tempo = 10000;
    song->curScene = 2;
    need = mia_song_bytes(song);
    buf = need > 0 ? (unsigned char *)malloc((size_t)need) : NULL;
    expect(buf != NULL && mia_song_export(song, buf, need) == 0, "scene bpm save", NULL);
    err[0] = 0;
    for (i = 0; i < MIA_CHANNELS; i++)
        got[i] = NULL;
    if (buf != NULL)
        mia_song_sample_frames(buf, need, frames, chans, err, (int)sizeof err);
    expect(buf != NULL
            && mia_song_import(back, buf, need, got, err, (int)sizeof err) == 0,
        err[0] ? err : "scene bpm open", NULL);
    expect(back->sceneTempo[0] == 10000, "scene 1 bpm saved", NULL);
    expect(back->sceneTempo[2] == 14000, "scene 3 bpm saved", NULL);
    expect(back->sceneTempo[1] == 6000, "other scenes keep their bpm", NULL);
    expect(back->tempo == 14000, "open scene owns the tempo", NULL);
    free(buf);
    free(back);
    free(song);
}

static void expect_same_pattern_instruments(void)
{
    MiaSong *song;
    MiaEngine *e;
    short *out;
    MiaClockPos pos;
    int i;
    int kept;

    song = (MiaSong *)calloc(1, sizeof *song);
    e = (MiaEngine *)calloc(1, sizeof *e);
    out = (short *)calloc(40000, sizeof(short));
    expect(song != NULL && e != NULL && out != NULL, "same-pattern engine", NULL);
    if (song == NULL || e == NULL || out == NULL) {
        free(song);
        free(e);
        free(out);
        return;
    }
    mia_song_init(song);
    song->ch[0].pat[0].length = 1;
    song->ch[0].pat[0].step[0].note = 60;
    song->ch[0].pat[0].step[0].amp = 200;
    song->ch[0].pat[0].step[0].dur = 2000;
    song->ch[0].voices = 1;
    song->kit[0][0].used = 1;
    song->kit[0][0].voices = 1;
    song->kit[0][0].instrument = MIA_SINE;
    song->kit[1][0].used = 1;
    song->kit[1][0].voices = 1;
    song->kit[1][0].instrument = MIA_SQUARE;
    song->curScene = 0;
    mia_engine_init(e, song, NULL);
    memset(&pos, 0, sizeof pos);
    mia_render(e, out, 2000, &pos, 6000, 4, 1);
    expect(e->voice[0].alive && e->voice[0].inst == MIA_SINE && e->voice[0].scene == 0,
        "mono note starts on scene 1", NULL);
    song->curScene = 1;
    e->mixScene = 1;
    mia_render(e, out, 20000, &pos, 6000, 4, 1);
    expect(e->voice[0].alive && !e->voice[0].tail && e->voice[0].inst == MIA_SQUARE
            && e->voice[0].scene == 1,
        "retrigger uses scene 2", NULL);
    kept = 0;
    for (i = 0; i < MIA_POLY - 1; i++) {
        if (!e->poly[0][i].alive || !e->poly[0][i].tail)
            continue;
        if (e->poly[0][i].inst == MIA_SINE && e->poly[0][i].scene == 0
                && e->poly[0][i].curNoteQ8 >= 60 * 256
                && e->poly[0][i].curNoteQ8 < 61 * 256)
            kept = 1;
    }
    expect(kept, "mono note finishes on scene 1", NULL);
    free(out);
    free(e);
    free(song);
}

static unsigned long heard_row(const MiaSong *song, const MiaClockPos *pos)
{
    unsigned long step;

    step = mia_step_of((unsigned long)(pos->mb_q16 >> 16), song->ch[0].divIndex);
    return mia_heard_row(&song->ch[0], step);
}

static void put_run_note(MiaStep *st, int note)
{
    st->note = (unsigned char)note;
    st->amp = 200;
    st->dur = 2000;
}

/* Play until channel 1 is on row, or give up. 4/1 at 60 bpm is one step
   every quarter second, so a few thousand frames stay inside one step. */
static int render_until_row(MiaEngine *e, MiaSong *song, short *out, MiaClockPos *pos, int row)
{
    int guard;

    for (guard = 0; guard < 40; guard++) {
        mia_render(e, out, 4000, pos, 6000, 4, 1);
        if ((int)heard_row(song, pos) >= row)
            return 1;
    }
    return 0;
}

static int render_until_pat(MiaEngine *e, MiaSong *song, short *out, MiaClockPos *pos, int pat)
{
    int guard;

    for (guard = 0; guard < 20; guard++) {
        mia_render(e, out, 4000, pos, 6000, 4, 1);
        if ((int)song->ch[0].playPat == pat)
            return 1;
    }
    return 0;
}

static void fill_two_patterns(MiaSong *song)
{
    int i;

    song->ch[0].pat[0].length = 16;
    song->ch[0].pat[1].length = 16;
    for (i = 0; i < 5; i++) {
        put_run_note(&song->ch[0].pat[0].step[i], 60 + i);
        put_run_note(&song->ch[0].pat[1].step[i], 72 + i);
    }
}

/* Toggling scenes starts the new scene at row 0. A pattern change on the
   next step still continues at the row it lands on. */
static void expect_scene_starts_at_top(void)
{
    MiaSong *song;
    MiaEngine *e;
    short *out;
    MiaClockPos pos;
    char msg[80];
    unsigned long row;

    song = (MiaSong *)calloc(1, sizeof *song);
    e = (MiaEngine *)calloc(1, sizeof *e);
    out = (short *)calloc(80000, sizeof(short));
    expect(song != NULL && e != NULL && out != NULL, "scene start engine", NULL);
    if (song == NULL || e == NULL || out == NULL) {
        free(song);
        free(e);
        free(out);
        return;
    }
    mia_song_init(song);
    fill_two_patterns(song);
    mia_engine_init(e, song, NULL);
    memset(&pos, 0, sizeof pos);
    expect(render_until_row(e, song, out, &pos, 3), "scene start reached row 3", NULL);
    row = heard_row(song, &pos);
    snprintf(msg, sizeof msg, "scene start is on row 3 (heard %lu)", row);
    expect(row == 3, msg, NULL);
    song->curScene = 1;
    song->ch[0].nextPat = 1;
    song->ch[0].nextWhen = 1;
    e->mixWait = 1;
    e->mixWhen = 1;
    e->mixScene = 0;
    expect(render_until_pat(e, song, out, &pos, 1), "scene start pattern landed", NULL);
    row = heard_row(song, &pos);
    snprintf(msg, sizeof msg, "new scene plays row 0 (heard %lu)", row);
    expect(row == 0 && e->voice[0].soundRow == 0, msg, NULL);
    expect(e->voice[0].alive && e->voice[0].curNoteQ8 >= 72 * 256
            && e->voice[0].curNoteQ8 < 73 * 256,
        "new scene plays its first note", NULL);

    mia_song_init(song);
    fill_two_patterns(song);
    mia_engine_init(e, song, NULL);
    memset(&pos, 0, sizeof pos);
    expect(render_until_row(e, song, out, &pos, 3), "same pattern reached row 3", NULL);
    e->restartRows = 1;
    mia_render(e, out, 1000, &pos, 6000, 4, 1);
    row = heard_row(song, &pos);
    snprintf(msg, sizeof msg, "same pattern restarts at row 0 (heard %lu)", row);
    expect(row == 0 && e->voice[0].soundRow == 0, msg, NULL);
    expect(e->voice[0].curNoteQ8 >= 60 * 256 && e->voice[0].curNoteQ8 < 61 * 256,
        "same pattern replays its first note", NULL);

    mia_song_init(song);
    fill_two_patterns(song);
    mia_engine_init(e, song, NULL);
    memset(&pos, 0, sizeof pos);
    expect(render_until_row(e, song, out, &pos, 3), "pattern next step reached row 3", NULL);
    song->ch[0].nextPat = 1;
    song->ch[0].nextWhen = 1;
    expect(render_until_pat(e, song, out, &pos, 1), "pattern next step landed", NULL);
    row = heard_row(song, &pos);
    snprintf(msg, sizeof msg, "pattern next step keeps the row (heard %lu)", row);
    expect(row == 4 && e->voice[0].soundRow == 4, msg, NULL);
    expect(e->voice[0].curNoteQ8 >= 76 * 256 && e->voice[0].curNoteQ8 < 77 * 256,
        "pattern next step plays that row", NULL);

    free(out);
    free(e);
    free(song);
}

static int pattern_row_at(const Screen *s, int y)
{
    char line[256];
    int n;
    int i;

    if (y < 0)
        return -1;
    screen_row(s, y, line, (int)sizeof line);
    i = 0;
    while (line[i] == ' ')
        i++;
    if (line[i] < '0' || line[i] > '9')
        return -1;
    n = 0;
    while (line[i] >= '0' && line[i] <= '9') {
        n = n * 10 + (line[i] - '0');
        i++;
    }
    return n;
}

/* The note cell is reversed. On the playhead row the cell is the one that is not. */
static int cursor_y(const Screen *s)
{
    int y;

    for (y = 0; y < s->rows; y++) {
        int cell;
        int gutter;

        cell = screen_rev(s, 5, y);
        gutter = screen_rev(s, 0, y);
        if (cell && !gutter)
            return y;
        if (gutter && !cell)
            return y;
    }
    return -1;
}

/* Follow scrolls the pattern under a cursor that stays on its screen line.
   < and > show line 0 and play from there, without moving that cursor. */
static void expect_cursor_holds(void)
{
    App *app;
    Screen screen;
    KeyIn k;
    int i;
    int y;
    int row;
    int under;

    app = app_new();
    expect(app != NULL, "cursor app", NULL);
    if (app == NULL)
        return;
    screen_open(&screen, 140, 40);
    for (i = 0; i < 80; i++) {
        k = ch_key('=');
        app_key(app, &k);
    }
    k = ch_key('R');
    app_key(app, &k);
    k = ch_key('k');
    app_key(app, &k);
    k = ch_key('k');
    app_key(app, &k);
    k = ch_key(']');
    app_key(app, &k);
    k = ch_key(']');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "8/1"), "faster division", &screen);
    y = cursor_y(&screen);
    row = pattern_row_at(&screen, y);
    expect(y >= 0 && row == 2, "cursor starts on row 2", &screen);
    k = ch_key('f');
    app_key(app, &k);
    k = ch_key(' ');
    k.shift = 1;
    app_key(app, &k);
    usleep(3000000);
    app_draw(app, &screen);
    under = pattern_row_at(&screen, y);
    expect(cursor_y(&screen) == y, "cursor stays put while the page scrolls", &screen);
    expect(under > 2, "pattern moved under the cursor", &screen);
    k = ch_key('>');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(cursor_y(&screen) == y, "cursor stays put on the scene change", &screen);
    expect(pattern_row_at(&screen, y) == row, "scene change keeps the cursor's screen line", &screen);
    expect(has(&screen, "  0 >"), "scene plays line 0", &screen);
    expect(has(&screen, "from the first step"), "scene starts at the beginning", &screen);
    screen_close(&screen);
    app_free(app);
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

    expect_sample_roundtrip();
    expect_wav_decode();
    expect_stereo_play();
    expect_scene_overlap();
    expect_scene_bpm_file();
    expect_same_pattern_instruments();
    expect_scene_starts_at_top();
    expect_cursor_holds();
    if (mkdtemp(dir) == NULL) {
        fprintf(stderr, "FAIL temp dir\n");
        return 1;
    }
    if (chdir(dir) != 0) {
        fprintf(stderr, "FAIL chdir\n");
        return 1;
    }
    setenv("MIA_DIR", dir, 1);
    app = app_new();
    expect(app != NULL, "app", NULL);
    if (app == NULL)
        return 1;
    screen_open(&screen, 140, 40);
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
    expect(has(&screen, "  0 >---"), "opening note", &screen);
    expect(has(&screen, "sine"), "opening sound", &screen);
    expect(has(&screen, "4/1"), "opening division", &screen);
    expect(has(&screen, "vol 0.90"), "opening volume", &screen);

    k = ch_key(';');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "pat 16"), "semicolon previous pattern", &screen);
    expect(has(&screen, "scene 1"), "scene in the title", &screen);
    k = ch_key('\'');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "pat 1   "), "quote next pattern", &screen);

    k = kind_key(KEYIN_UP, 0);
    k.meta = 1;
    app_key(app, &k);
    k = kind_key(KEYIN_RIGHT, 0);
    k.meta = 1;
    app_key(app, &k);
    app_key(app, &k);
    app_key(app, &k);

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

    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    k = ch_key('p');
    app_key(app, &k);
    k = ch_key('d');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "E4"), "letter", &screen);
    k = ch_key('p');
    app_key(app, &k);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    k = ch_key('i');
    app_key(app, &k);

    audio = (short *)calloc(44100 * 2, sizeof(short));
    for (i = 0; i < 6; i++)
        app_audio_fill(app, audio, 44100);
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
    k = ch_key('~');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Follow playhead"), "settings page", &screen);
    expect(has(&screen, "Project Settings"), "settings title", &screen);
    expect(has(&screen, "SET"), "settings page name", &screen);
    expect(has(&screen, "off"), "follow starts off", &screen);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "on"), "follow toggled on", &screen);
    k = kind_key(KEYIN_ESCAPE, 0);
    app_key(app, &k);
    k = ch_key('k');
    app_key(app, &k);
    k = ch_key('k');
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
    k = ch_key('i');
    app_key(app, &k);
    k = ch_key('i');
    app_key(app, &k);

    k = ch_key('i');
    app_key(app, &k);
    for (i = 0; i < 13; i++) {
        k = ch_key('l');
        app_key(app, &k);
    }
    k = ch_key('k');
    app_key(app, &k);
    k = ch_key('k');
    app_key(app, &k);
    k = ch_key('k');
    app_key(app, &k);
    k = kind_key(KEYIN_UP, 0);
    k.meta = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "61.00"), "tempo nudged", &screen);
    k = ch_key('j');
    app_key(app, &k);
    for (i = 0; i < 12; i++) {
        k = ch_key('j');
        app_key(app, &k);
    }

    k = ctrl_key('s');
    app_key(app, &k);
    k = ctrl_key('s');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Saved"), "saved hint", &screen);
    expect(access("new-project", R_OK) == 0, "project file", NULL);

    k = ctrl_key('s');
    app_key(app, &k);
    k = kind_key(KEYIN_DOWN, 0);
    app_key(app, &k);
    k = kind_key(KEYIN_UP, 0);
    app_key(app, &k);
    k = ctrl_key('s');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Saved"), "save from the name", &screen);

    k = ctrl_key('s');
    app_key(app, &k);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Editing"), "return edits the save name", &screen);
    k = ch_key('z');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "new-projectz"), "save name takes a letter", &screen);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Moving"), "return leaves the save name", &screen);
    expect(access("new-projectz", R_OK) != 0, "leaving the name does not write", NULL);
    k = kind_key(KEYIN_ESCAPE, 0);
    app_key(app, &k);

    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    k = ch_key('p');
    app_key(app, &k);
    k = ch_key('a');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "C4"), "edited after save", &screen);
    k = ch_key('p');
    app_key(app, &k);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);

    k = ctrl_key('o');
    app_key(app, &k);
    k = ch_key('k');
    app_key(app, &k);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Opened"), "opened hint", &screen);
    expect(has(&screen, "E4"), "project restored", &screen);
    expect(has(&screen, "61.00"), "tempo restored", &screen);

    k = ch_key('m');
    app_key(app, &k);
    k = ch_key('s');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "MUTE"), "mute on scene 1", &screen);
    expect(has(&screen, "SOLO"), "solo on scene 1", &screen);
    k = ch_key('>');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "scene  2"), "next scene", &screen);
    expect(!has(&screen, "MUTE"), "scene 2 is not muted", &screen);
    expect(!has(&screen, "SOLO"), "scene 2 is not solo", &screen);
    expect(has(&screen, "60.00"), "scene 2 brings its bpm", &screen);
    expect(!has(&screen, "61.00"), "scene 1 bpm left with the scene", &screen);
    k = ch_key('<');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "MUTE"), "mute returns with the scene", &screen);
    expect(has(&screen, "SOLO"), "solo returns with the scene", &screen);
    expect(has(&screen, "61.00"), "scene 1 bpm returns", &screen);
    k = ch_key('m');
    app_key(app, &k);
    k = ch_key('s');
    app_key(app, &k);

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
    expect(has(&screen, "chorus"), "chorus box", &screen);
    expect(has(&screen, "+-- delay"), "delay box", &screen);
    k = ctrl_key('l');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "kit 2"), "kit above track 2", &screen);
    k = ctrl_key('k');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "2 CH2"), "down from a kit is its track", &screen);
    k = ctrl_key('k');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "SCENE"), "scene under track 2", &screen);
    k = ctrl_key('k');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "CHAIN"), "chain under scene", &screen);
    k = ctrl_key('i');
    app_key(app, &k);
    k = ctrl_key('i');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "2 CH2"), "up from scene returns to the track", &screen);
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
    expect(has(&screen, "ctrl-9"), "help scenes", &screen);
    expect(has(&screen, "edit the cell"), "help edit", &screen);
    expect(has(&screen, "1-8               that track"), "help table", &screen);
    for (i = 0; i < 5; i++) {
        k = kind_key(KEYIN_DOWN, 0);
        k.meta = 1;
        app_key(app, &k);
    }
    app_draw(app, &screen);
    expect(has(&screen, "ctrl-o"), "help open", &screen);
    expect(has(&screen, "new project"), "help new project", &screen);

    k = kind_key(KEYIN_ESCAPE, 0);
    app_key(app, &k);
    k = ch_key('1');
    app_key(app, &k);
    for (i = 0; i < 3; i++) {
        k = ch_key('l');
        app_key(app, &k);
    }
    k = ctrl_key('c');
    k.shift = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Copied"), "copy value", &screen);
    expect(has(&screen, "E4"), "copy did not type a note", &screen);
    k = ch_key('k');
    app_key(app, &k);
    k = ctrl_key('v');
    k.shift = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Pasted"), "paste value", &screen);
    expect(has(&screen, "  1  ---"), "pasted volume", &screen);
    k = ch_key('R');
    app_key(app, &k);
    k = ctrl_key('c');
    app_key(app, &k);
    k = ch_key('k');
    app_key(app, &k);
    k = ctrl_key('v');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "  1  E4"), "pasted line", &screen);

    k = ch_key('f');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Stick to cursor"), "f sticks to the cursor", &screen);
    k = ch_key('f');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Follow playhead"), "f follows the playhead", &screen);
    k = ch_key('e');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "ENV"), "envelope page", &screen);
    expect(has(&screen, "attack"), "envelope attack", &screen);

    k = ch_key('1');
    app_key(app, &k);
    k = ch_key('R');
    app_key(app, &k);
    k = ch_key('J');
    app_key(app, &k);
    for (i = 0; i < 9; i++) {
        k = ch_key('l');
        app_key(app, &k);
    }
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    k = ch_key('b');
    app_key(app, &k);
    k = ch_key('1');
    app_key(app, &k);
    k = ch_key('4');
    app_key(app, &k);
    k = ch_key('0');
    app_key(app, &k);
    k = kind_key(KEYIN_RETURN, 0);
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
    expect(has(&screen, "wav-export.wav"), "wav name", &screen);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    k = ch_key('4');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "scene    14"), "scene field takes a digit", &screen);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    k = ch_key('k');
    app_key(app, &k);
    k = ch_key('i');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "scene    14"), "return leaves the scene field", &screen);
    for (i = 0; i < 4; i++) {
        k = ch_key('k');
        app_key(app, &k);
    }
    k = ch_key('i');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "wav-export.wav"), "i leaves the file name", &screen);
    expect(!has(&screen, "wav-export.wavi"), "i is not typed into the name", &screen);
    k = ch_key('k');
    app_key(app, &k);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    k = ch_key('r');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "wav-export.wavr"), "wav name takes r", &screen);
    k = kind_key(KEYIN_DELETE, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "wav-export.wav"), "delete removes the typed letter", &screen);
    expect(!has(&screen, "wav-export.wavr"), "the extra letter is gone", &screen);
    k = kind_key(KEYIN_RETURN, 0);
    app_key(app, &k);
    k = ch_key('i');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(!has(&screen, "wav-export.wavi"), "return leaves the file name", &screen);
    k = ctrl_key('e');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "Wrote"), "wav written", &screen);
    {
        FILE *fp;
        unsigned char hdr[12];

        fp = fopen("wav-export.wav", "rb");
        expect(fp != NULL, "wav file", NULL);
        if (fp != NULL) {
            expect(fread(hdr, 1, 12, fp) == 12, "wav header", NULL);
            expect(memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "WAVE", 4) == 0,
                "wav riff", NULL);
            fclose(fp);
        }
    }
    k = kind_key(KEYIN_ESCAPE, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "SCENE"), "escape leaves wav", &screen);
    k = ch_key('1');
    app_key(app, &k);
    k = ch_key('9');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "pat 2"), "next pattern", &screen);
    expect(has(&screen, "16 steps"), "pattern length", &screen);
    k = ch_key('i');
    k.meta = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "17 steps"), "option-i inserts", &screen);
    k = kind_key(KEYIN_DELETE, 0);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "17 steps"), "delete leaves the row", &screen);
    k = kind_key(KEYIN_DELETE, 1);
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "17 steps"), "shift-delete keeps the row", &screen);
    expect(has(&screen, "Cleared"), "shift-delete clears the line", &screen);

    screen_close(&screen);
    screen_open(&screen, 130, 40);
    app_draw(app, &screen);
    expect(has(&screen, "BPM 140"), "status bpm", &screen);
    expect(has(&screen, "oct"), "status octave", &screen);
    k = ch_key('J');
    app_key(app, &k);
    for (i = 0; i < 9; i++) {
        k = ch_key('l');
        app_key(app, &k);
    }
    app_draw(app, &screen);
    expect(has(&screen, "probability"), "command key", &screen);
    k = ch_key('v');
    app_key(app, &k);
    k = ch_key('l');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "*"), "loop mark", &screen);

    k = ctrl_key('n');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "are you sure?"), "ctrl-n asks", &screen);
    expect(has(&screen, "press y to accept"), "ctrl-n says y", &screen);
    k = ch_key('n');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(!has(&screen, "are you sure?"), "other key cancels", &screen);
    expect(has(&screen, "17 steps"), "cancel keeps the pattern", &screen);
    k = ctrl_key('n');
    app_key(app, &k);
    k = ch_key('y');
    app_key(app, &k);
    app_draw(app, &screen);
    expect(has(&screen, "New project"), "y starts a new project", &screen);
    expect(has(&screen, "16 steps"), "new project is empty", &screen);
    expect(has(&screen, "  0 >---"), "new project has no notes", &screen);
    expect(!has(&screen, "are you sure?"), "prompt closes", &screen);

    k = ch_key(' ');
    k.shift = 1;
    app_key(app, &k);
    k = ch_key('.');
    app_key(app, &k);
    usleep(50000);
    audio = (short *)calloc(44100 * 2, sizeof(short));
    app_audio_fill(app, audio, 2000);
    app_draw(app, &screen);
    expect(has(&screen, "play 1 next 2"), "scene waits for the pattern", &screen);
    expect(has(&screen, "at the end"), "scene queues to the end", &screen);
    k = ch_key('>');
    k.shift = 1;
    app_key(app, &k);
    app_draw(app, &screen);
    expect(!has(&screen, "play 1 next"), "shift > does not queue", &screen);
    expect(has(&screen, "from the first step"), "shift > starts at the top", &screen);
    expect(has(&screen, "scene 3"), "shift > landed on the scene", &screen);
    expect(has(&screen, "  0 >"), "shift > plays the first step", &screen);
    free(audio);
    k = ch_key(' ');
    app_key(app, &k);

    k = ctrl_key('q');
    app_key(app, &k);
    expect(app_quit(app), "quit", NULL);

    screen_close(&screen);
    app_free(app);
    unlink("new-project");
    unlink("wav-export.wav");
    rmdir(dir);
    if (gFail == 0) {
        printf("ok\n");
        return 0;
    }
    printf("%d failed\n", gFail);
    return 1;
}
