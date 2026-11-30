/*
 * jamwire.h - shared clock math for Jam Sync.
 *
 * Both the Mac OS 9 app and the modern test app include this file.
 * It has no toolbox calls and no sockets, so a music app can include it
 * and only ask "where is the beat right now?"
 *
 * Time base
 *   Positions are millibeats: 1000 millibeats = 1 beat.
 *   Tempo is BPM times 100, so 120.00 BPM is the number 12000.
 *   A machine predicts the beat from an anchor:
 *     millibeats = anchor_mb + (now - anchor_us) * tempo_x100 / 6000000
 *   Between packets the machines freewheel on their own clocks.
 *   A packet only corrects them. The correction follows a smoothed
 *   error, so one late packet does not move the beat. A jump that
 *   stays for three packets still snaps.
 *
 * Nudge
 *   Positive nudge_us means this machine plays later.
 *   The value on the wire is never nudged. Nudge is local, except when
 *   the master nudges: that shifts the shared anchor, so everyone follows.
 *
 * Wire packet, 24 bytes, big-endian:
 *    0  'J' 'A' 'M' '1'
 *    4  version (1)
 *    5  message type (1 = clock)
 *    6  flags: bit0 running, bit1 sender is master
 *    7  beats per bar
 *    8  tempo_x100          (u16)
 *   10  position millibeats (u32)
 *   14  sender id           (u32)
 *   18  sequence            (u16)
 *   20  reserved, send as 0 (u32)
 *
 * How another app on the same vintage Mac reads the clock
 *   Jam Sync publishes a JamShared block through Gestalt selector 'Jsyc'
 *   (0x4A737963). Read the selector once, at startup, and keep the pointer.
 *   Do not call Gestalt from a sound interrupt. Then, from anywhere:
 *
 *     unsigned long long now = ... Microseconds() packed into one value ...
 *     JamShared local;
 *     if (jam_shared_read(shared, &local)) {
 *         unsigned long mb = jam_shared_predict(&local, now);
 *         unsigned beat = (mb / 1000) % local.beats_per_bar;
 *     }
 *
 *   The anchor is updated a few times a second. You extrapolate with
 *   Microseconds(), so your audio loop does not need to wait on this app.
 */

#ifndef JAMWIRE_H
#define JAMWIRE_H

#define JAM_PORT 31920
#define JAM_VERSION 1
#define JAM_MSG_CLOCK 1
#define JAM_PACKET_BYTES 24
#define JAM_MAGIC0 'J'
#define JAM_MAGIC1 'A'
#define JAM_MAGIC2 'M'
#define JAM_MAGIC3 '1'

#define JAM_FLAG_RUNNING 0x01
#define JAM_FLAG_MASTER  0x02

#define JAM_GESTALT 0x4A737963UL /* 'Jsyc' */
#define JAM_SHARED_VERSION 1
#define JAM_SHARED_MASTER 0x01
#define JAM_SHARED_LOCKED 0x02

#define JAM_TEMPO_MIN 2000   /* 20.00 BPM */
#define JAM_TEMPO_MAX 40000  /* 400.00 BPM */
#define JAM_TEMPO_DEFAULT 12000
#define JAM_BEATS_DEFAULT 4

/* millibeats = elapsed_us * tempo_x100 / JAM_US_DIV */
#define JAM_US_DIV ((long long)6000000)

/* Filtered errors inside this band are left alone. */
#define JAM_DEADBAND_US 1500L
/* A single packet this far off is ignored. Three in a row still snap. */
#define JAM_SNAP_US 20000L
#define JAM_OUTLIER_US 8000L
/* Largest correction applied to one accepted packet. */
#define JAM_SLEW_STEP_US 500L

typedef struct JamClock {
    unsigned long long anchor_us;
    unsigned long anchor_mb;
    unsigned int tempo_x100;
    unsigned int beats_per_bar;
    int running;
    int master;
    long nudge_us;
    unsigned long self_id;
    unsigned long master_id;
    unsigned long long last_rx_us;
    int heard;
    int other_master;
    unsigned int last_seq;
    unsigned long last_sender;
    int have_seq;
    long long filt_us;
    long long outlier_us;
    int filt_have;
    int outlier_n;
} JamClock;

/*
 * Published to other apps on this same machine.
 * Every field is volatile so a sound interrupt can read a stable copy
 * while the sync app writes, using the sequence number as the guard.
 * seq is odd while a write is in progress and even when the block is stable.
 */
typedef struct JamShared {
    volatile unsigned long seq;
    volatile unsigned long magic;
    volatile unsigned long version;
    volatile unsigned long tempo_x100;
    volatile unsigned long anchor_mb;
    volatile unsigned long anchor_us_hi;
    volatile unsigned long anchor_us_lo;
    volatile unsigned long beats_per_bar;
    volatile unsigned long running;
    volatile long nudge_us;
    volatile unsigned long flags;
    volatile unsigned long master_id;
} JamShared;

typedef struct JamPacket {
    unsigned int tempo_x100;
    unsigned long pos_mb;
    unsigned long sender;
    unsigned int beats_per_bar;
    unsigned int flags;
    unsigned int sequence;
} JamPacket;

static unsigned int jam_clamp_tempo(unsigned int tempo)
{
    if (tempo < JAM_TEMPO_MIN)
        return JAM_TEMPO_MIN;
    if (tempo > JAM_TEMPO_MAX)
        return JAM_TEMPO_MAX;
    return tempo;
}

static void jam_init(JamClock *c, unsigned long self_id)
{
    c->anchor_us = 0;
    c->anchor_mb = 0;
    c->tempo_x100 = JAM_TEMPO_DEFAULT;
    c->beats_per_bar = JAM_BEATS_DEFAULT;
    c->running = 0;
    c->master = 0;
    c->nudge_us = 0;
    /* The wire field is 4 bytes. On a 64-bit Mac, unsigned long is wider. */
    c->self_id = self_id & 0xFFFFFFFFUL;
    if (c->self_id == 0)
        c->self_id = 1;
    c->master_id = 0;
    c->last_rx_us = 0;
    c->heard = 0;
    c->other_master = 0;
    c->last_seq = 0;
    c->last_sender = 0;
    c->have_seq = 0;
    c->filt_us = 0;
    c->outlier_us = 0;
    c->filt_have = 0;
    c->outlier_n = 0;
}

/* Position on the wire, before this machine's local nudge. */
static unsigned long jam_predict_raw(const JamClock *c, unsigned long long now)
{
    long long mb;

    if (!c->running || c->tempo_x100 == 0)
        return c->anchor_mb;
    mb = (long long)c->anchor_mb
        + (((long long)(now - c->anchor_us)) * (long long)c->tempo_x100) / JAM_US_DIV;
    if (mb < 0)
        return 0;
    if (mb > (long long)4294967295UL)
        return 4294967295UL;
    return (unsigned long)mb;
}

static unsigned long long jam_nudged_now(const JamClock *c, unsigned long long now)
{
    if (!c->running || c->nudge_us == 0)
        return now;
    if (c->nudge_us > 0) {
        if (now <= (unsigned long long)c->nudge_us)
            return 0;
        return now - (unsigned long long)c->nudge_us;
    }
    return now + (unsigned long long)(-(long long)c->nudge_us);
}

/* Position this machine should play, after local nudge. */
static unsigned long jam_predict(const JamClock *c, unsigned long long now)
{
    return jam_predict_raw(c, jam_nudged_now(c, now));
}

static unsigned long long jam_time_of_mb(const JamClock *c, unsigned long mb)
{
    long long rel;
    long long elapsed;
    long long t;

    if (c->tempo_x100 == 0)
        return c->anchor_us;
    rel = (long long)mb - (long long)c->anchor_mb;
    elapsed = (rel * JAM_US_DIV) / (long long)c->tempo_x100;
    t = (long long)c->anchor_us + (long long)c->nudge_us + elapsed;
    if (t < 0)
        return 0;
    return (unsigned long long)t;
}

static long long jam_beat_period_us(const JamClock *c)
{
    if (c->tempo_x100 == 0)
        return 0;
    return (((long long)1000) * JAM_US_DIV) / (long long)c->tempo_x100;
}

static void jam_reanchor(JamClock *c, unsigned long mb, unsigned long long now)
{
    c->anchor_mb = mb;
    c->anchor_us = now;
    c->filt_have = 0;
    c->filt_us = 0;
    c->outlier_n = 0;
}

static void jam_set_tempo(JamClock *c, unsigned int tempo, unsigned long long now)
{
    unsigned long mb = jam_predict_raw(c, now);
    c->tempo_x100 = jam_clamp_tempo(tempo);
    jam_reanchor(c, mb, now);
}

static void jam_set_meter(JamClock *c, unsigned int beats)
{
    if (beats < 2)
        beats = 2;
    if (beats > 8)
        beats = 8;
    c->beats_per_bar = beats;
}

static void jam_start(JamClock *c, unsigned long long now)
{
    unsigned long mb = jam_predict_raw(c, now);
    jam_reanchor(c, mb, now);
    c->running = 1;
}

static void jam_stop(JamClock *c, unsigned long long now)
{
    unsigned long mb = jam_predict_raw(c, now);
    jam_reanchor(c, mb, now);
    c->running = 0;
}

static void jam_to_one(JamClock *c, unsigned long long now)
{
    jam_reanchor(c, 0, now);
}

/* Positive delta delays the shared timeline (master only). */
static void jam_shift(JamClock *c, long delta_us, unsigned long long now)
{
    long long mb = (long long)jam_predict_raw(c, now);
    long long shift = ((long long)delta_us * (long long)c->tempo_x100) / JAM_US_DIV;
    mb -= shift;
    if (mb < 0)
        mb = 0;
    jam_reanchor(c, (unsigned long)mb, now);
}

static void jam_nudge_local(JamClock *c, long delta_us)
{
    c->nudge_us += delta_us;
    if (c->nudge_us > 500000L)
        c->nudge_us = 500000L;
    if (c->nudge_us < -500000L)
        c->nudge_us = -500000L;
}

static void jam_take_master(JamClock *c, unsigned long long now)
{
    /* Keep the beat we were already playing, nudge included, so the click
       does not jump when this machine takes over. */
    unsigned long mb = jam_predict(c, now);
    jam_reanchor(c, mb, now);
    c->nudge_us = 0;
    c->master = 1;
    c->master_id = c->self_id;
    c->other_master = 0;
}

static void jam_release_master(JamClock *c)
{
    c->master = 0;
}

static int jam_locked(const JamClock *c, unsigned long long now)
{
    if (c->master)
        return 1;
    if (!c->heard)
        return 0;
    if (now < c->last_rx_us)
        return 1;
    return (now - c->last_rx_us) < (unsigned long long)2000000;
}

static void jam_pack(unsigned char *d, const JamPacket *p)
{
    unsigned long tempo = p->tempo_x100;
    unsigned long pos = p->pos_mb;
    unsigned long sender = p->sender;
    unsigned int seq = p->sequence;

    d[0] = JAM_MAGIC0;
    d[1] = JAM_MAGIC1;
    d[2] = JAM_MAGIC2;
    d[3] = JAM_MAGIC3;
    d[4] = JAM_VERSION;
    d[5] = JAM_MSG_CLOCK;
    d[6] = (unsigned char)p->flags;
    d[7] = (unsigned char)p->beats_per_bar;
    d[8] = (unsigned char)(tempo >> 8);
    d[9] = (unsigned char)tempo;
    d[10] = (unsigned char)(pos >> 24);
    d[11] = (unsigned char)(pos >> 16);
    d[12] = (unsigned char)(pos >> 8);
    d[13] = (unsigned char)pos;
    d[14] = (unsigned char)(sender >> 24);
    d[15] = (unsigned char)(sender >> 16);
    d[16] = (unsigned char)(sender >> 8);
    d[17] = (unsigned char)sender;
    d[18] = (unsigned char)(seq >> 8);
    d[19] = (unsigned char)seq;
    d[20] = 0;
    d[21] = 0;
    d[22] = 0;
    d[23] = 0;
}

static int jam_unpack(const unsigned char *d, int len, JamPacket *p)
{
    if (len < JAM_PACKET_BYTES)
        return 0;
    if (d[0] != JAM_MAGIC0 || d[1] != JAM_MAGIC1 || d[2] != JAM_MAGIC2 || d[3] != JAM_MAGIC3)
        return 0;
    if (d[4] != JAM_VERSION || d[5] != JAM_MSG_CLOCK)
        return 0;
    p->flags = d[6];
    p->beats_per_bar = d[7];
    p->tempo_x100 = ((unsigned int)d[8] << 8) | (unsigned int)d[9];
    p->pos_mb = ((unsigned long)d[10] << 24) | ((unsigned long)d[11] << 16)
        | ((unsigned long)d[12] << 8) | (unsigned long)d[13];
    p->sender = ((unsigned long)d[14] << 24) | ((unsigned long)d[15] << 16)
        | ((unsigned long)d[16] << 8) | (unsigned long)d[17];
    p->sequence = ((unsigned int)d[18] << 8) | (unsigned int)d[19];
    return 1;
}

/*
 * Fold one received clock packet into our clock.
 * Returns 1 if the packet was used.
 * *hard is set when the phase jumped (start, stop, tempo, or a large error)
 * so the click scheduler can re-aim. Small errors are absorbed a little at
 * a time and *hard stays 0.
 */
static void jam_snap(JamClock *c, const JamPacket *p, unsigned long long now, int *hard)
{
    int packet_running;

    packet_running = (p->flags & JAM_FLAG_RUNNING) ? 1 : 0;
    c->tempo_x100 = jam_clamp_tempo(p->tempo_x100);
    c->running = packet_running;
    jam_reanchor(c, p->pos_mb, now);
    c->filt_have = 0;
    c->filt_us = 0;
    c->outlier_n = 0;
    if (hard)
        *hard = 1;
}

static int jam_apply(JamClock *c, const JamPacket *p, unsigned long long now, int *hard)
{
    long long pred;
    long long err_mb;
    long long err_us;
    long long step_us;
    long long step_mb;
    int tempo_changed;
    int run_changed;
    int packet_running;

    if (hard)
        *hard = 0;
    if (p->sender == c->self_id)
        return 0;
    if ((p->flags & JAM_FLAG_MASTER) == 0)
        return 0;
    if (c->have_seq && p->sender == c->last_sender && p->sequence == c->last_seq)
        return 0;
    if (p->sender != c->last_sender)
        c->filt_have = 0;

    c->last_seq = p->sequence;
    c->last_sender = p->sender;
    c->have_seq = 1;
    c->last_rx_us = now;

    if (c->master) {
        c->other_master = 1;
        return 1;
    }

    c->other_master = 0;
    c->heard = 1;
    c->master_id = p->sender;
    if (p->beats_per_bar >= 2 && p->beats_per_bar <= 8)
        c->beats_per_bar = p->beats_per_bar;

    packet_running = (p->flags & JAM_FLAG_RUNNING) ? 1 : 0;
    tempo_changed = (p->tempo_x100 != c->tempo_x100);
    run_changed = (packet_running != (c->running ? 1 : 0));
    pred = (long long)jam_predict_raw(c, now);
    err_mb = (long long)p->pos_mb - pred;
    if (c->tempo_x100 == 0)
        err_us = 0;
    else
        err_us = (err_mb * JAM_US_DIV) / (long long)c->tempo_x100;

    /* Start, stop, and tempo are intentional. Follow them at once. */
    if (tempo_changed || run_changed || (!c->running && !packet_running && err_mb != 0)) {
        jam_snap(c, p, now, hard);
        return 1;
    }

    /*
     * Phase. A late packet makes a one-off error. Ignore it.
     * Remember the smoothed error and move only a little toward that.
     */
    if (!c->filt_have) {
        if (err_us > (long long)JAM_SNAP_US || err_us < -(long long)JAM_SNAP_US) {
            jam_snap(c, p, now, hard);
            return 1;
        }
        c->filt_us = err_us;
        c->filt_have = 1;
        c->outlier_n = 0;
    } else if (err_us > c->filt_us + (long long)JAM_OUTLIER_US
        || err_us < c->filt_us - (long long)JAM_OUTLIER_US) {
        if (c->outlier_n > 0
            && err_us < c->outlier_us + (long long)3000
            && err_us > c->outlier_us - (long long)3000)
            c->outlier_n++;
        else {
            c->outlier_n = 1;
            c->outlier_us = err_us;
        }
        if (c->outlier_n >= 3)
            jam_snap(c, p, now, hard);
        return 1;
    } else {
        c->outlier_n = 0;
        c->filt_us += (err_us - c->filt_us) / 8;
    }

    if (c->filt_us <= (long long)JAM_DEADBAND_US && c->filt_us >= -(long long)JAM_DEADBAND_US)
        return 1;
    if ((err_us > 0 && c->filt_us < 0) || (err_us < 0 && c->filt_us > 0))
        return 1;

    step_us = c->filt_us / 4;
    if (step_us > (long long)JAM_SLEW_STEP_US)
        step_us = (long long)JAM_SLEW_STEP_US;
    if (step_us < -(long long)JAM_SLEW_STEP_US)
        step_us = -(long long)JAM_SLEW_STEP_US;
    if (step_us == 0)
        step_us = (c->filt_us > 0) ? 1 : -1;
    step_mb = (step_us * (long long)c->tempo_x100) / JAM_US_DIV;
    if (step_mb == 0)
        step_mb = (step_us > 0) ? 1 : -1;
    if ((long long)c->anchor_mb + step_mb < 0)
        c->anchor_mb = 0;
    else
        c->anchor_mb = (unsigned long)((long long)c->anchor_mb + step_mb);
    return 1;
}

static void jam_publish(JamShared *s, const JamClock *c, int locked)
{
    unsigned long flags = 0;
    unsigned long seq;

    if (s == 0)
        return;
    if (c->master)
        flags |= JAM_SHARED_MASTER;
    if (locked)
        flags |= JAM_SHARED_LOCKED;
    /* Odd seq means a write is in progress. Even means the block is stable. */
    seq = s->seq + 1;
    if ((seq & 1UL) == 0)
        seq++;
    s->seq = seq;
    s->magic = JAM_GESTALT;
    s->version = JAM_SHARED_VERSION;
    s->tempo_x100 = c->tempo_x100;
    s->anchor_mb = c->anchor_mb;
    s->anchor_us_hi = (unsigned long)(c->anchor_us >> 32);
    s->anchor_us_lo = (unsigned long)(c->anchor_us & 0xFFFFFFFFUL);
    s->beats_per_bar = c->beats_per_bar;
    s->running = (unsigned long)(c->running ? 1 : 0);
    s->nudge_us = c->nudge_us;
    s->flags = flags;
    s->master_id = c->master ? c->self_id : c->master_id;
    s->seq = seq + 1;
}

static int jam_shared_read(const JamShared *s, JamShared *out)
{
    int spins = 0;
    unsigned long s1;
    unsigned long s2;

    if (s == 0 || out == 0)
        return 0;
    do {
        s1 = s->seq;
        out->seq = s1;
        out->magic = s->magic;
        out->version = s->version;
        out->tempo_x100 = s->tempo_x100;
        out->anchor_mb = s->anchor_mb;
        out->anchor_us_hi = s->anchor_us_hi;
        out->anchor_us_lo = s->anchor_us_lo;
        out->beats_per_bar = s->beats_per_bar;
        out->running = s->running;
        out->nudge_us = s->nudge_us;
        out->flags = s->flags;
        out->master_id = s->master_id;
        s2 = s->seq;
        spins++;
    } while ((s1 != s2 || (s1 & 1UL)) && spins < 8);
    if (s1 != s2 || (s1 & 1UL))
        return 0;
    if (out->magic != JAM_GESTALT || out->version != JAM_SHARED_VERSION)
        return 0;
    return 1;
}

static unsigned long jam_shared_predict(const JamShared *s, unsigned long long now)
{
    JamClock c;

    jam_init(&c, 0);
    c.anchor_us = ((unsigned long long)s->anchor_us_hi << 32) | (unsigned long long)s->anchor_us_lo;
    c.anchor_mb = s->anchor_mb;
    c.tempo_x100 = (unsigned int)s->tempo_x100;
    c.beats_per_bar = (unsigned int)s->beats_per_bar;
    c.running = (int)s->running;
    c.nudge_us = s->nudge_us;
    return jam_predict(&c, now);
}

#endif /* JAMWIRE_H */
