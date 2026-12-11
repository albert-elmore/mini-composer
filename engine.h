/*
 * Sequencer and synth for MIA SEQ.
 *
 * No toolbox calls. The Mac app and the host test both link this.
 *
 * Clock
 *   The app turns a Jam Sync anchor into a MiaClockPos (millibeats in
 *   16.16 fixed point) and hands that to mia_render. Inside one buffer
 *   the position advances one sample at a time, so a step can begin on
 *   the sample that belongs to that beat.
 *
 * Pattern
 *   Eight channels. Each has its own division of the beat and its own
 *   row count. A row is:
 *     note  00 rest, 01-7F MIDI note, FF tie
 *     amp   00-FF
 *     pan   00 left, 80 center, FF right
 *     p4    sine harmonic, square width, noise loop, wav start
 *     atk   00-FF maps to 0-500 ms
 *     sus   the volume fade after the key goes up, 1-30000 ms.
 *           The level falls across that whole time. 0xFFFF does not fade.
 *     dur   how long the key stays down, 1-2000 ms, counted after the
 *           attack. The instrument keeps sounding the whole time, and
 *           noise keeps looping. 0xFFFF holds until a rest.
 *   00 on the note is a rest. It does not cut a duration that is still
 *   running. On a held duration it is the key going up, and sustain is
 *   the fade. The other columns on a rest are left unused.
 *   FF keeps the oscillator where it is and glides amp, pan, and p4.
 *
 * Noise
 *   The note is a sample-and-hold on the noise loop. Note 127 holds
 *   for one sample, which is the noise with no sample and hold. Each
 *   octave down doubles the hold. P4 is the loop length: 0 is
 *   2 seconds, and 255 is 1 ms.
 *
 * Command columns
 *   Three of them on each step. CM means command. A column holds one
 *   special command: probability, swing, slide, or a BPM change.
 *   The first column wins when the same command is written twice.
 *   A BPM command sets the tempo in whole beats per minute. When
 *   several tracks fire one on the same millibeat, track 1 wins,
 *   then track 2, and so on. A later millibeat can change it again.
 *
 * Slide command
 *   MIA_CMD_SLIDE glides note, volume, pan, and P4 from this step to
 *   the next one, across the time until that next step. The oscillator
 *   does not restart. The next step's sustain and duration take over.
 *
 * Patterns and scenes
 *   Each track has 16 patterns. Playback keeps the pattern that is
 *   already running until that loop wraps, then takes the queued one
 *   and starts it at row 0. Notes already sounding finish and overlap
 *   that next pattern. A scene is a pattern number for every track,
 *   plus that scene's own instrument on every track. Launching one
 *   queues those patterns, and its mute, solo, and tempo, the same way.
 *   They change together when the queue lands. A new scene starts at
 *   row 0, on the next step or at the end of the pattern. A pattern
 *   queued on its own for the next step keeps the row. Each scene stores its
 *   own BPM. A BPM command can still move the clock while that scene
 *   plays. The next scene brings its own BPM back. A note that is still
 *   sustaining keeps the instrument it started with until it ends.
 *
 * Mute group
 *   Tracks that share a group number share a polyphony limit. The
 *   default is 1, so a new note cuts the older notes in the group
 *   down to that count. The note that just started is kept.
 *
 * Side chain
 *   A master track is the trigger. While its note is held, every
 *   slave in the same group is ducked by the amount stored on that
 *   slave. 255 is silence. 0 does not duck.
 *
 * LFO
 *   Sixteen of them. Each one is aimed at one track. Shape is sine,
 *   square, saw, or inverted saw.
 *   Rate is a period in milliseconds, or a length in quarter-measures
 *   locked to the clock (4 = one bar, 13 = three bars and a quarter).
 *   Depth 0 is off. On pitch, volume, pan, and p4 the LFO runs while
 *   the note sounds. Depth 255 is ±12 semitones, or ±255 on the others.
 *   On attack, sustain, and duration it is read once, when the note
 *   starts. Saw climbs. Inverted saw falls.
 *
 * Slide
 *   song->slideMs glides pitch, amplitude, pan, and p4 when a step
 *   changes them. The first note on a channel lands at once, so the
 *   opening event does not sweep up from silence. Master volume is not
 *   this control. It always glides over 100 ms.
 *
 * Phase
 *   Sine and square restart at the beginning of the cycle on every
 *   trigger. Noise restarts at the beginning of its loop. A wav
 *   restarts at the start point selected by p4. The kit's root key
 *   is the note that plays the file at its own rate. C4 is the default.
 *
 * Key map
 *   An instrument holds up to 16 samples. Each one owns a span of
 *   notes. A span of one note plays the file at its recorded speed,
 *   which is a drum. A wider span is pitched from the sample's root,
 *   so one file can cover the keyboard. The narrowest span that
 *   contains the note wins.
 */

#ifndef MIA_ENGINE_H
#define MIA_ENGINE_H

#define MIA_CHANNELS 8
#define MIA_LFOS 14
#define MIA_ENVS 8
#define MIA_KIT_LFOS 12
#define MIA_KIT_ENVS 3
#define MIA_PLAY_LFOS (MIA_CHANNELS * MIA_KIT_LFOS)
#define MIA_PLAY_ENVS (MIA_CHANNELS * MIA_KIT_ENVS)
#define MIA_MAX_ROWS 256
#define MIA_CMDS 3
#define MIA_PATTERNS 16
#define MIA_SCENES 16
#define MIA_GROUPS 8
#define MIA_PAT_NONE 255
#define MIA_POLY 12         /* sounding notes on one instrument */
#define MIA_KITS 16
#define MIA_ZONES 16        /* samples on one instrument, each with a key range */
#define MIA_CHAIN 16
#define MIA_RATE 44100
#define MIA_NOISE_SECONDS 3
#define MIA_NOISE_FRAMES (MIA_RATE * MIA_NOISE_SECONDS)
#define MIA_RELEASE_SAMPLES 220          /* 5 ms, so a cut does not click */
#define MIA_MASTER_SLIDE_SAMPLES (MIA_RATE / 10) /* 100 ms, fixed */
#define MIA_DIV_COUNT 13

#define MIA_SINE 0
#define MIA_SQUARE 1
#define MIA_NOISE 2
#define MIA_WAV 3
#define MIA_TABLE 4
#define MIA_INST_COUNT 5
#define MIA_WT_LEN 600          /* one Adventure Kid cycle */
#define MIA_CHO_LEN 4096        /* chorus delay, power of two */
#define MIA_DLY_LEN 65536       /* stereo delay, power of two, holds 1000 ms */

#define MIA_NOTE_REST 0x00
#define MIA_NOTE_TIE 0xFF

#define MIA_CMD_NONE 0
#define MIA_CMD_PROB 1          /* cmdArg is the percent chance the step plays */
#define MIA_CMD_SWING 2         /* cmdArg 0 is 100% early, 100 is on the grid, 200 is 100% late */
#define MIA_CMD_SLIDE 3         /* glide every param to the next step */
#define MIA_CMD_BPM 4           /* cmdArg is a whole BPM, 20..255. Track 1 wins ties */

#define MIA_SC_OFF 0
#define MIA_SC_MASTER 1
#define MIA_SC_SLAVE 2

#define MIA_GATE_HOLD 65535     /* sustain or duration: do not time out */
#define MIA_SUS_MAX_MS 30000
#define MIA_REL_MAX_MS 30000    /* instrument and kit release */
#define MIA_DUR_MAX_MS 4000
#define MIA_LFO_MAX_MS 6000

#define MIA_DIV_4_1 8
#define MIA_DIV_8_1 10

#define MIA_LFO_SINE 0
#define MIA_LFO_SQUARE 1
#define MIA_LFO_SAW 2
#define MIA_LFO_ISAW 3

#define MIA_LFO_MS 0
#define MIA_LFO_BAR 1

#define MIA_DEST_PITCH 0
#define MIA_DEST_VOL 1
#define MIA_DEST_PAN 2
#define MIA_DEST_P4 3
#define MIA_DEST_ATK 4
#define MIA_DEST_SUS 5
#define MIA_DEST_DUR 6
#define MIA_DEST_CUT 7
#define MIA_DEST_LFO 8          /* envelope aims at one LFO's depth */
#define MIA_DEST_LFO_RATE 9     /* envelope aims at one LFO's speed */
#define MIA_DEST_COUNT 8

typedef struct MiaZone {
    unsigned char lo;           /* 0 is an empty slot. Otherwise the low note */
    unsigned char hi;           /* high note. Equal to lo plays as a drum */
    unsigned char root;         /* note that plays a chromatic sample at file speed */
    unsigned char drum;         /* 1 is recorded speed. A one-note span is a drum */
    char fileName[32];
    const short *sample;
    unsigned long sampleFrames;
    unsigned char sampleCh;     /* 1 mono, 2 interleaved stereo */
} MiaZone;

typedef struct MiaStep {
    unsigned char note;
    unsigned char chord[2];    /* more notes on this step. 0 is none */
    unsigned char amp;
    unsigned char pan;
    unsigned char p4;
    unsigned char atk;
    unsigned short sus;         /* 1..30000 ms, or MIA_GATE_HOLD */
    unsigned short dur;         /* 1..4000 ms, or MIA_GATE_HOLD */
    unsigned short hz;          /* 0 follows the note. Otherwise the pitch in Hz */
    unsigned char cmd[MIA_CMDS];    /* MIA_CMD_* , first slot wins a duplicate */
    unsigned char cmdArg[MIA_CMDS]; /* probability, swing, or whole BPM */
    unsigned char filt;         /* 0 off, 1 low pass, 2 high pass */
    unsigned short cut;         /* cutoff in Hz when the filter is on */
} MiaStep;

typedef struct MiaPattern {
    unsigned short length;      /* 1..256 */
    unsigned char kit;          /* 0 is the channel instrument. 1..16 is a kit */
    MiaStep step[MIA_MAX_ROWS];
} MiaPattern;

typedef struct MiaChainLine {
    unsigned char pat;          /* 0..15, ignored when times is 0 */
    unsigned char times;        /* how many loops, 0 ends the chain */
} MiaChainLine;

typedef struct MiaLfo {
    unsigned char shape;
    unsigned char mode;         /* ms, or quarter-measures of a bar */
    unsigned char dest;
    unsigned char depth;        /* 0 is off */
    unsigned char track;        /* 0..7 a channel. 8 is LFO 1, 9 is LFO 2, and so on */
    unsigned short ms;          /* period, 10..6000 */
    unsigned short barsQ;       /* 1 = 1/64 bar, 16 = 1/4 bar, 64 = 1 bar */
} MiaLfo;

typedef struct MiaEnv {
    unsigned char track;        /* channel whose notes open this envelope */
    unsigned char dest;         /* pitch, volume, pan, p4, or cutoff */
    unsigned char depth;        /* 0 is off. Scales how much of the envelope reaches dest */
    unsigned short atkMs;       /* rise, 0 is instant */
    unsigned short decMs;       /* fall from the peak to the sustain level */
    unsigned char susLvl;       /* 0..255, held while the note is down */
    unsigned short relMs;       /* fall to zero after the note */
} MiaEnv;

typedef struct MiaChannel {
    unsigned char instrument;
    unsigned char divIndex;
    unsigned char mute;         /* 1 blocks new notes. A sounding note keeps going */
    unsigned char hzMode;       /* 1 edits and shows pitch in Hz */
    unsigned char mixVol;       /* 0..255 channel fader, 255 is unity */
    unsigned char mixPan;       /* 0 left, 128 center and unity, 255 right */
    signed char tune;           /* semitones, -48..48, added to every note */
    unsigned char instFilt;     /* 0 off, 1 low pass, 2 high pass. The step wins when it is on */
    unsigned short instCut;     /* cutoff for instFilt */
    unsigned char muteGroup;    /* 0 none, 1..8 */
    unsigned char scRole;       /* MIA_SC_OFF, MIA_SC_MASTER, or MIA_SC_SLAVE */
    unsigned char scGroup;      /* 0 none, 1..8 */
    unsigned char scDepth;      /* slave duck, 0 none, 255 silence */
    unsigned char editPat;      /* pattern on screen */
    unsigned char playPat;      /* pattern the engine is reading */
    unsigned char nextPat;      /* queued pattern, or MIA_PAT_NONE */
    unsigned char nextWhen;     /* 0 when the longest pattern ends, 1 on the next step */
    unsigned char voices;       /* 1..MIA_POLY notes sounding at once */
    unsigned short adsrA;       /* amplitude attack, ms. 0 keeps the step attack */
    unsigned short adsrD;       /* decay to the sustain level, ms */
    unsigned char adsrS;        /* sustain level 0..255. 255 is full */
    unsigned short adsrR;       /* release, ms. 0 keeps the step fade */
    unsigned char chainRow;     /* which chain line is playing */
    unsigned char chainLeft;    /* loops still to go on that line */
    MiaChainLine chain[MIA_CHAIN];
    unsigned long patOrigin;    /* absolute step where playPat row 0 began. Not saved */
    unsigned char loopOn;       /* audition loop. Not saved */
    unsigned char loopPat;
    unsigned short loopLo;
    unsigned short loopHi;
    unsigned char solo;         /* blocks new notes on every other track. The scene table is saved */
    MiaPattern pat[MIA_PATTERNS];
    const short *sample;
    unsigned long sampleFrames;
    unsigned char sampleCh;     /* 1 mono, 2 interleaved stereo. 0 is mono */
    char fileName[32];
    MiaZone zone[MIA_ZONES];
} MiaChannel;

typedef struct MiaKit {
    unsigned char used;
    unsigned char instrument;
    signed char tune;
    unsigned char filt;
    unsigned short cut;
    unsigned char voices;
    unsigned short adsrA;
    unsigned short adsrD;
    unsigned char adsrS;
    unsigned short adsrR;
    char fileName[32];
    const short *sample;
    unsigned long sampleFrames;
    unsigned char sampleCh;     /* 1 mono, 2 interleaved stereo. 0 is mono */
    MiaLfo lfo[MIA_KIT_LFOS];
    MiaEnv env[MIA_KIT_ENVS];
    unsigned char envLfo[MIA_KIT_ENVS]; /* which LFO, when an envelope's dest is LFO depth */
    unsigned short wtIndex;     /* which single-cycle wave, when the instrument is table */
    unsigned char choDelay;     /* chorus tap delay, 0 short .. 255 long */
    unsigned char choDepth;     /* how far the taps wobble */
    unsigned char choSpeed;     /* speed of that wobble */
    unsigned char choMix;       /* 0 dry, 255 wet */
    unsigned char choFb;        /* feedback of the taps */
    unsigned char choWidth;     /* 0 mono, 255 full stereo */
    unsigned char choOn;        /* 1 runs the chorus on this kit, any sound */
    unsigned char dlyOn;        /* 1 runs the stereo delay */
    unsigned short dlyMs;       /* delay time, 2..1000 ms */
    unsigned char dlyFb;        /* delay feedback, 0 one repeat .. 255 a long tail */
    unsigned char dlyMix;       /* 0 dry, 128 both, 255 the echo only */
    unsigned char wavRoot;      /* note that plays a wav at its recorded speed */
    unsigned short wavLoopLo;   /* loop start, 0..10000, hundredths of a percent */
    unsigned short wavLoopHi;   /* loop end. At or below the start, the sample plays once */
    unsigned short wavFade;     /* loop crossfade, milliseconds */
    MiaZone zone[MIA_ZONES];
} MiaKit;

#define MIA_KEEP_DIR 1024
#define MIA_KEEP_FILE 48
#define MIA_KEEP_PROJ 256

typedef struct MiaSong {
    MiaChannel ch[MIA_CHANNELS];
    MiaLfo lfo[MIA_LFOS];
    MiaEnv env[MIA_ENVS];
    unsigned char master;       /* 0..255, audio taper */
    unsigned short slideMs;     /* 0..2000, not used for master */
    unsigned short tempo;       /* live BPM times 100, 2000..40000 */
    unsigned short sceneTempo[MIA_SCENES]; /* BPM times 100 stored on each scene */
    unsigned char groupPoly[MIA_GROUPS];          /* voices allowed in mute group 1..8 */
    unsigned char scenePat[MIA_SCENES][MIA_CHANNELS]; /* pattern index per track */
    unsigned char curScene;     /* scene last launched, 0..15 */
    unsigned char sceneMute[MIA_SCENES][MIA_CHANNELS]; /* mute for each scene */
    unsigned char sceneSolo[MIA_SCENES][MIA_CHANNELS]; /* solo for each scene */
    MiaKit kit[MIA_SCENES][MIA_KITS]; /* instrument for each scene. A sounding note keeps its scene */
    char exportDir[MIA_KEEP_DIR];   /* last wav folder */
    char exportName[MIA_KEEP_FILE]; /* last wav file */
    char projectDir[MIA_KEEP_DIR];  /* last project folder */
    char projectName[MIA_KEEP_PROJ];
    char sampleDir[MIA_KEEP_DIR];   /* last folder a sample was loaded from */
} MiaSong;

typedef struct MiaVoice {
    int alive;
    int releasing;
    int sounded;                /* has played at least one note */
    int haveStep;
    unsigned long stepIndex;
    int soundRow;               /* row whose volume, pan, and P4 are live */
    int tail;                   /* 1 finishes the previous pattern and ignores the new grid */
    int inst;
    unsigned int phase;         /* sine / square, wraps at 32 bits */
    unsigned long long pos;     /* wav / noise, 16 fractional bits */
    long curNoteQ8;
    long fromNote;
    long tgtNote;
    long curAmp;
    long fromAmp;
    long tgtAmp;
    long curPan;
    long fromPan;
    long tgtPan;
    long curP4;
    long fromP4;
    long tgtP4;
    long slideLeft;
    long slideTotal;
    long env;                   /* 0..32767 */
    long attackLeft;
    long attackTotal;
    long lifeLeft;              /* -1 holds the gate open */
    long releaseLeft;
    long releaseTotal;
    long releaseFrom;
    long fadeSamples;           /* sustain fade, used when the gate ends */
    int fadeHold;               /* sustain FF: stay up when the gate ends */
    long fadeAcc;               /* Q8 level, counts down across the sustain */
    long fadeStep;              /* subtracted from fadeAcc each sample */
    long lastOsc;
    long lastOscR;              /* right ear, when a wav is stereo */
    int slideArm;               /* row a slide command is heading for, or -1 */
    unsigned long born;         /* order of the last note-on, for mute groups */
    int shLeft;                 /* noise sample-and-hold samples still to go */
    long filtY;                 /* one-pole filter memory */
    long filtYR;                /* right ear, so a stereo wav keeps its image */
    int curFilt;
    int curCut;
    int home;                   /* channel this voice belongs to */
    long decayLeft;
    long decayTotal;
    long susEnv;                /* 0..32767 level after the decay */
    unsigned char zoneBank;     /* 0 legacy sample, 1 channel map, 2 kit map */
    unsigned char zoneSlot;
    unsigned char wavDrum;      /* 1 plays the file at recorded speed */
    unsigned char wavRoot;      /* chromatic root, or 0 to use the kit root */
    unsigned char scene;        /* scene whose kit this note keeps until it ends */
} MiaVoice;

/* Millibeats are Q16. err is the Bresenham remainder, 0..264599. */
typedef struct MiaClockPos {
    unsigned long long mb_q16;
    unsigned int err;
} MiaClockPos;

typedef struct MiaEngine {
    MiaSong *song;
    const short *noise;
    MiaVoice voice[MIA_CHANNELS];
    MiaVoice poly[MIA_CHANNELS][MIA_POLY - 1]; /* extra notes besides the lead */
    int wasRunning;
    long masterCur;             /* curved gain, Q16, 0..65535 */
    long masterFrom;
    int masterByte;
    int mixVolCur[MIA_CHANNELS]; /* smoothed fader, so a nudge does not click */
    int mixPanCur[MIA_CHANNELS];
    long masterLeft;
    long masterTotal;
    /* The on-screen RMS meter is gone. Render no longer fills these.
       mia_db10_from_mean_square is still here for when that meter returns. */
    unsigned long long msAvg;
    unsigned long long chMsAvg[MIA_CHANNELS];
    volatile int levelDb10;     /* tenths of a dB, -10000 is silence */
    volatile int chLevelDb10[MIA_CHANNELS]; /* per channel, before master */
    volatile int levelClip;     /* stays set for a few buffers */
    int clipHold;
    unsigned int renderTempo;   /* tempo_x100 of the buffer being rendered */
    unsigned int tempoLatch;    /* BPM command this buffer, times 100. 0 is none */
    int tempoLock;              /* 1 while an external clock owns the tempo */
    int scCur[MIA_CHANNELS];    /* smoothed side-chain gain, 0..256. 256 is unity */
    unsigned long bornSeq;      /* counts note-ons for mute groups */
    unsigned long triggers[MIA_CHANNELS];
    unsigned int lfoPhase[MIA_SCENES][MIA_PLAY_LFOS]; /* free-running ms oscillators */
    int lfoAmt[MIA_SCENES][MIA_PLAY_LFOS];            /* depth heard by an LFO this one modulates */
    int lfoRate[MIA_SCENES][MIA_PLAY_LFOS];           /* rate offset applied on the next sample */
    int lfoShape[MIA_SCENES][MIA_PLAY_LFOS];          /* shape step applied on the next sample */
    unsigned long roll;              /* probability rolls */
    unsigned long lastMb;           /* last millibeat the sequencer checked */
    int haveMb;
    int envStage[MIA_SCENES][MIA_PLAY_ENVS]; /* 0 idle, 1 attack, 2 decay, 3 sustain, 4 release */
    long envLeft[MIA_SCENES][MIA_PLAY_ENVS];
    long envTotal[MIA_SCENES][MIA_PLAY_ENVS];
    int envFrom[MIA_SCENES][MIA_PLAY_ENVS];  /* level where the release started */
    int envLevel[MIA_SCENES][MIA_PLAY_ENVS]; /* 0..255 */
    const short *hear;          /* sample audition, or null */
    unsigned long hearFrames;
    unsigned char hearChans;    /* 1 or 2, matching hear */
    int hearCh;
    short choL[MIA_SCENES][MIA_CHANNELS][MIA_CHO_LEN];
    short choR[MIA_SCENES][MIA_CHANNELS][MIA_CHO_LEN];
    unsigned int choPos[MIA_SCENES][MIA_CHANNELS];
    unsigned int choPhase[MIA_SCENES][MIA_CHANNELS][6];
    short dlyL[MIA_SCENES][MIA_CHANNELS][MIA_DLY_LEN];
    short dlyR[MIA_SCENES][MIA_CHANNELS][MIA_DLY_LEN];
    unsigned int dlyPos[MIA_SCENES][MIA_CHANNELS];
    int freshQueue;             /* a shared pattern switch just landed this step */
    int restartRows;            /* the next grid point plays every track from row 0 */
    int mixWait;                /* mute, solo, and tempo still belong to mixScene */
    int mixWhen;                /* 0 at the pattern end, 1 on the next step */
    int mixScene;
} MiaEngine;

int mia_hz_from_note(int note);
long mia_note_q8_from_hz(int hz);

extern const short mia_sine[1024];
extern const unsigned int mia_phase_inc[128];
extern const unsigned short mia_pan_l[256];
extern const unsigned short mia_pan_r[256];
extern const unsigned int mia_noise_loop[256];
extern const unsigned short mia_log_frac[256];

/* 0 when the name has no note. Otherwise the MIDI note, C4 is 60. */
int mia_note_from_name(const char *name);

int mia_wt_count(void);
const char *mia_wt_name(int index);
const short *mia_wt_samples(int index);

void mia_song_init(MiaSong *song);
void mia_engine_init(MiaEngine *e, MiaSong *song, const short *noise);
void mia_engine_stop(MiaEngine *e);
/* Notes already sounding keep their oscillator and finish. The new pattern does not rewrite them. */
void mia_hold_tails(MiaEngine *e, int channel);
void mia_make_noise(short *dst, int frames);

void mia_clock_from_anchor(MiaClockPos *pos,
    unsigned long anchor_mb,
    unsigned long long anchor_us,
    unsigned long long now,
    unsigned int tempo,
    long nudge_us,
    int running);

void mia_preview(MiaEngine *e, int channel, unsigned char note);
void mia_preview_wav(MiaEngine *e, int channel, const short *pcm,
    unsigned long frames, int chans);
unsigned long mia_heard_row(const MiaChannel *ch, unsigned long step);
void mia_render(MiaEngine *e, short *interleaved, int frames,
    MiaClockPos *pos, unsigned int tempo, unsigned int meter, int running);

unsigned long mia_step_of(unsigned long mb, int divIndex);
unsigned long mia_mb_of_step(unsigned long step, int divIndex);
unsigned long mia_row_of(unsigned long mb, int divIndex, int length);
void mia_bar_beat(unsigned long mb, unsigned int meter,
    unsigned long *bar, unsigned long *beat);

const char *mia_div_name(int divIndex);
const char *mia_inst_name(int inst);

long mia_audio_gain(int knob);          /* 0..255 knob to Q16 gain, square taper */
int mia_attack_samples(unsigned char atk);
int mia_sustain_samples(unsigned short sus);
int mia_duration_samples(unsigned short dur);
int mia_ms_from_samples(int samples);
int mia_ms_of_attack(unsigned char atk);
int mia_ms_of_gate(unsigned short gate);         /* -1 when the value is hold */
unsigned char mia_attack_byte(int ms);
unsigned short mia_gate_ms(int ms);              /* 1..30000, negative is hold */
int mia_noise_hold(int note);                    /* samples; 1 at note 127 */
int mia_lfo_wave(int shape, unsigned int phase); /* -32768..32767 */
int mia_lfo_offset(int wave, int depth);         /* about -depth..depth */
unsigned int mia_lfo_phase_bar(unsigned short barsQ, unsigned int meter,
    unsigned long mb);
unsigned int mia_lfo_ms_inc(unsigned short ms);
unsigned int mia_loop_frames(unsigned int p4);
int mia_square_percent(int p4);
int mia_wav_start_index(unsigned long frames, int p4);
int mia_wav_start_percent(int p4);
int mia_db10_from_mean_square(unsigned long long meanSquare);

/* Project file. Big-endian, magic 'MiaS', version 25. Samples are included.
   Versions 1 through 10 are still read. Their sustain and duration bytes
   are converted to milliseconds. Version 4 stored 16 LFOs; the first 4
   are kept. Version 11 stores three command columns, 16 patterns per
   track, instrument settings, mute groups, side chains, and scenes.
   Version 12 adds chord notes, per-instrument voices, amplitude ADSR,
   kits, and pattern chains.    Version 15 stores the wavetable cycle and
   the chorus on each kit. Version 16 stores how many chorus copies.
   Version 17 stores the last export path and the last project path.
   Version 18 replaces that chorus with delay, depth, speed, mix,
   feedback, and width. Version 19 stores the wav root key, loop
   points, and loop crossfade. Version 20 stores the chorus switch
   and the stereo delay.    Version 21 stores how many channels each
   sample has. One channel is mono. Two channels are interleaved
   left, right. Older files load as mono.
   Version 22 stores the sample folder and up to 16 keyed samples
   on each track and each kit.
   Version 23 stores mute and solo for every scene. Older files
   keep the saved mute on every scene. Solo starts off.
   Version 24 stores each scene's instruments. Older files copy
   the saved instruments onto every scene. A later edit belongs
   to the scene that was open.
   Version 25 stores a BPM for every scene. Older files use the
   saved tempo on every scene. Opening a scene uses its BPM.
   Older files open as one voice and no kit.
   Older files open as pattern 1 on every track.
   mia_song_bytes returns -1 if a sample is longer than 30 seconds.
   mia_song_sample_frames fills framesOut with frame counts and chansOut
   with 1 or 2, so the caller can allocate frames * channels shorts.
   samples[i] receives that channel's PCM and may be null when the
   count is 0. Both import and export return 0 on success. */
long mia_song_bytes(const MiaSong *song);
int mia_song_export(const MiaSong *song, unsigned char *dst, long cap);
int mia_song_sample_frames(const unsigned char *src, long size,
    unsigned long *framesOut, unsigned char *chansOut, char *err, int errLen);
int mia_song_import(MiaSong *dst, const unsigned char *src, long size,
    short **samples, char *err, int errLen);

/* 0 on success. err receives a short reason. dstCap is in frames. */
/* dst holds dstCap frames. A stereo file writes two shorts per frame,
   interleaved left, right, so the buffer must hold dstCap * 2 shorts.
   outChans receives 1 or 2. */
int mia_wav_decode(const unsigned char *bytes, long size,
    short *dst, long dstCap, long *outFrames, int *outChans,
    char *err, int errLen);

#endif
