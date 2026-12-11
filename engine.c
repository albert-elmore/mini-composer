/*
 * See engine.h for the musical rules. This file is integer only so the
 * Sound Manager callback on OS 9 can call it without the FPU.
 */

#include "engine.h"

#include <stdlib.h>
#include <string.h>

static const unsigned char kDivNum[MIA_DIV_COUNT] = {
    1, 1, 1, 2, 1, 3, 2, 3, 4, 6, 8, 12, 16
};
static const unsigned char kDivDen[MIA_DIV_COUNT] = {
    4, 3, 2, 3, 1, 2, 1, 1, 1, 1, 1,  1,  1
};
static const char *kDivName[MIA_DIV_COUNT] = {
    "1/4", "1/3", "1/2", "2/3", "1/1", "3/2",
    "2/1", "3/1", "4/1", "6/1", "8/1", "12/1", "16/1"
};
static const char *kInstName[MIA_INST_COUNT] = {
    "sine", "square", "noise", "wav", "table"
};

static int clamp_div(int divIndex)
{
    if (divIndex < 0)
        return 0;
    if (divIndex >= MIA_DIV_COUNT)
        return MIA_DIV_COUNT - 1;
    return divIndex;
}

static int clamp_byte(long v)
{
    if (v < 0)
        return 0;
    if (v > 255)
        return 255;
    return (int)v;
}

/* (a * b) >> shift. Built from 16-bit pieces so a long long shift in
   the sound interrupt cannot turn a sine into a full-scale square. */
static long mul_shr(long a, long b, int shift)
{
    unsigned long ua;
    unsigned long ub;
    unsigned long p0;
    unsigned long p1;
    unsigned long p2;
    unsigned long p3;
    unsigned long mid;
    unsigned long low;
    unsigned long high;
    unsigned long result;
    int neg;

    if (a == 0 || b == 0 || shift < 0 || shift > 31)
        return 0;
    neg = 0;
    if (a < 0) {
        neg = 1;
        a = -a;
    }
    if (b < 0) {
        neg = !neg;
        b = -b;
    }
    ua = (unsigned long)a;
    ub = (unsigned long)b;
    p0 = (ua & 0xFFFFUL) * (ub & 0xFFFFUL);
    p1 = (ua & 0xFFFFUL) * (ub >> 16);
    p2 = (ua >> 16) * (ub & 0xFFFFUL);
    p3 = (ua >> 16) * (ub >> 16);
    mid = (p0 >> 16) + (p1 & 0xFFFFUL) + (p2 & 0xFFFFUL);
    low = (p0 & 0xFFFFUL) | (mid << 16);
    high = p3 + (p1 >> 16) + (p2 >> 16) + (mid >> 16);
    if (shift == 0)
        result = low;
    else
        result = (low >> shift) | (high << (32 - shift));
    if (neg)
        return -(long)result;
    return (long)result;
}

long mia_audio_gain(int knob)
{
    unsigned int v;

    /*
     * Square taper. A linear knob stays loud until the bottom because
     * loudness follows the log of amplitude, and a hot mix is already
     * clipped, so the top of a straight fader does nothing.
     * 255 is unity. 128 is about a quarter, which is -12 dB.
     */
    v = (unsigned int)clamp_byte(knob);
    if (v == 0)
        return 0;
    return (long)(((unsigned long long)v * (unsigned long long)v * 65535ULL) / 65025ULL);
}

static long lerp(long a, long b, long num, long den)
{
    if (den <= 0)
        return b;
    return a + (long)(((long long)(b - a) * (long long)num) / (long long)den);
}

const char *mia_div_name(int divIndex)
{
    return kDivName[clamp_div(divIndex)];
}

const char *mia_inst_name(int inst)
{
    if (inst < 0 || inst >= MIA_INST_COUNT)
        return "?";
    return kInstName[inst];
}

int mia_attack_samples(unsigned char atk)
{
    /* 0..500 ms */
    return (int)(((long)atk * (MIA_RATE / 2)) / 255);
}

static int samples_from_ms(int ms)
{
    if (ms < 1)
        ms = 1;
    return (int)(((long)ms * (long)MIA_RATE) / 1000L);
}

static int gate_ms_of(unsigned short code, int maxMs)
{
    int ms;

    if (code == MIA_GATE_HOLD)
        return -1;
    ms = (int)code;
    if (ms < 1)
        ms = 1;
    if (ms > maxMs)
        ms = maxMs;
    return ms;
}

/* LFO offsets are milliseconds. Hold stays held. */
static int bend_gate(unsigned short code, int offset, int maxMs)
{
    int ms;

    ms = gate_ms_of(code, maxMs);
    if (ms < 0)
        return -1;
    ms += offset;
    if (ms < 1)
        ms = 1;
    if (ms > maxMs)
        ms = maxMs;
    return ms;
}

int mia_sustain_samples(unsigned short sus)
{
    int ms;

    ms = gate_ms_of(sus, MIA_SUS_MAX_MS);
    if (ms < 0)
        return -1;
    return samples_from_ms(ms);
}

int mia_duration_samples(unsigned short dur)
{
    int ms;

    ms = gate_ms_of(dur, MIA_DUR_MAX_MS);
    if (ms < 0)
        return -1;
    return samples_from_ms(ms);
}

int mia_ms_from_samples(int samples)
{
    if (samples <= 0)
        return 0;
    return (int)(((long)samples * 1000L) / MIA_RATE);
}

int mia_ms_of_attack(unsigned char atk)
{
    return mia_ms_from_samples(mia_attack_samples(atk));
}

int mia_ms_of_gate(unsigned short gate)
{
    if (gate == MIA_GATE_HOLD)
        return -1;
    if (gate < 1)
        return 1;
    return (int)gate;
}

unsigned char mia_attack_byte(int ms)
{
    if (ms < 0)
        ms = 0;
    if (ms > 500)
        ms = 500;
    return (unsigned char)((ms * 255 + 250) / 500);
}

unsigned short mia_gate_ms(int ms)
{
    if (ms < 0)
        return MIA_GATE_HOLD;
    if (ms < 1)
        ms = 1;
    if (ms > MIA_SUS_MAX_MS)
        ms = MIA_SUS_MAX_MS;
    return (unsigned short)ms;
}

/* Versions 1-3 stored sustain and duration as a byte. 255 was hold.
   0 was about 5 ms, which the screen showed as 4. */
static unsigned short old_gate_code(unsigned int b)
{
    int samples;
    int ms;

    if (b >= 255)
        return MIA_GATE_HOLD;
    samples = (int)(220L + ((long)b * (88200L - 220L)) / 254L);
    ms = (int)(((long)samples * 1000L) / (long)MIA_RATE);
    if (ms < 1)
        ms = 1;
    if (ms > MIA_SUS_MAX_MS)
        ms = MIA_SUS_MAX_MS;
    return (unsigned short)ms;
}

static long sine_at(unsigned int phase);

int mia_lfo_wave(int shape, unsigned int phase)
{
    if (shape == MIA_LFO_SQUARE)
        return (phase < 0x80000000u) ? 32767 : -32767;
    if (shape == MIA_LFO_SAW)
        return (int)(phase >> 16) - 32768;
    if (shape == MIA_LFO_ISAW)
        return 32767 - (int)(phase >> 16);
    return (int)sine_at(phase);
}

int mia_lfo_offset(int wave, int depth)
{
    if (depth < 0)
        depth = 0;
    if (depth > 255)
        depth = 255;
    return (int)(((long)wave * (long)depth) / 32768L);
}

unsigned int mia_lfo_phase_bar(unsigned short barsQ, unsigned int meter, unsigned long mb)
{
    unsigned long cycle;
    unsigned long pos;

    if (barsQ < 1)
        barsQ = 1;
    if (barsQ > 1024)
        barsQ = 1024;
    if (meter < 1)
        meter = 4;
    if (meter > 32)
        meter = 32;
    cycle = (unsigned long)barsQ * (unsigned long)meter * 1000UL / 64UL;
    if (cycle < 1)
        cycle = 1;
    pos = mb % cycle;
    return (unsigned int)(((unsigned long long)pos << 32) / (unsigned long long)cycle);
}

unsigned int mia_lfo_ms_inc(unsigned short ms)
{
    unsigned long period;

    if (ms < 10)
        ms = 10;
    if (ms > MIA_LFO_MAX_MS)
        ms = MIA_LFO_MAX_MS;
    period = (unsigned long)ms * 441UL / 10UL;
    if (period < 1)
        period = 1;
    return (unsigned int)((1ULL << 32) / (unsigned long long)period);
}

unsigned int mia_loop_frames(unsigned int p4)
{
    if (p4 > 255)
        p4 = 255;
    /* 0 is the full window. Higher values tighten the loop. */
    return mia_noise_loop[255u - p4];
}

int mia_noise_hold(int note)
{
    unsigned int top;
    unsigned int inc;
    unsigned int hold;

    if (note >= 127)
        return 1;
    if (note < 1)
        note = 1;
    top = mia_phase_inc[127];
    inc = mia_phase_inc[note];
    if (inc < 1)
        inc = 1;
    hold = (top + (inc / 2u)) / inc;
    if (hold < 1)
        hold = 1;
    if (hold > 16384u)
        hold = 16384u;
    return (int)hold;
}

static unsigned int square_width(int p4)
{
    /* 50% at 0, about 6% at 255. */
    unsigned int full = 0x80000000u;
    unsigned int thin = 0x0F5C28F6u;

    p4 = clamp_byte(p4);
    return full - (unsigned int)(((unsigned long long)(full - thin) * (unsigned int)p4) / 255u);
}

int mia_square_percent(int p4)
{
    return (int)(((unsigned long long)square_width(p4) * 100ULL) >> 32);
}

int mia_wav_start_percent(int p4)
{
    p4 = clamp_byte(p4);
    return p4 * 90 / 255;
}

int mia_wav_start_index(unsigned long frames, int p4)
{
    unsigned long start;

    if (frames < 2)
        return 0;
    p4 = clamp_byte(p4);
    start = (unsigned long)(((unsigned long long)(frames - 1) * (unsigned long)p4 * 9ULL) / (255ULL * 10ULL));
    if (start >= frames)
        start = frames - 1;
    return (int)start;
}

static int floor_log2_u64(unsigned long long x)
{
    int n;

    n = 0;
    if (x >= (1ULL << 32)) {
        x >>= 32;
        n += 32;
    }
    if (x >= (1ULL << 16)) {
        x >>= 16;
        n += 16;
    }
    if (x >= (1ULL << 8)) {
        x >>= 8;
        n += 8;
    }
    if (x >= (1ULL << 4)) {
        x >>= 4;
        n += 4;
    }
    if (x >= (1ULL << 2)) {
        x >>= 2;
        n += 2;
    }
    if (x >= (1ULL << 1))
        n += 1;
    return n;
}

static int log2_q16(unsigned long long x)
{
    int exp;
    unsigned int norm;
    unsigned int frac;

    if (x == 0)
        return 0;
    exp = floor_log2_u64(x);
    if (exp >= 16)
        norm = (unsigned int)(x >> (exp - 16));
    else
        norm = (unsigned int)(x << (16 - exp));
    /* norm is Q16 with the leading 1 at bit 16, so bits 15..8 are the fraction. */
    frac = (norm >> 8) & 255u;
    return (exp << 16) + (int)mia_log_frac[frac];
}

int mia_db10_from_mean_square(unsigned long long meanSquare)
{
    int lg;
    long long num;
    long long db10;

    if (meanSquare == 0)
        return -10000;
    /*
     * dB = 10 * log10(ms / 32768^2) = (log2(ms) - 30) * 3.0103
     * db10 = dB * 10 = (log2(ms) - 30) * 30.103
     * log2 is Q16, so num = (log2 - 30) * 65536.
     * db10 = num * 30103 / 65536000
     */
    lg = log2_q16(meanSquare);
    num = (long long)lg - (30LL << 16);
    db10 = (num * 30103LL + (num >= 0 ? 32768000LL : -32768000LL)) / 65536000LL;
    if (db10 < -9900)
        db10 = -9900;
    if (db10 > 990)
        db10 = 990;
    return (int)db10;
}

unsigned long mia_step_of(unsigned long mb, int divIndex)
{
    unsigned long num;
    unsigned long den;

    divIndex = clamp_div(divIndex);
    num = kDivNum[divIndex];
    den = kDivDen[divIndex];
    return (unsigned long)(((unsigned long long)mb * num) / (1000ULL * den));
}

unsigned long mia_row_of(unsigned long mb, int divIndex, int length)
{
    unsigned long step;

    if (length < 1)
        length = 1;
    if (length > MIA_MAX_ROWS)
        length = MIA_MAX_ROWS;
    step = mia_step_of(mb, divIndex);
    return step % (unsigned long)length;
}

void mia_bar_beat(unsigned long mb, unsigned int meter,
    unsigned long *bar, unsigned long *beat)
{
    unsigned long beats;

    if (meter < 1)
        meter = 1;
    beats = mb / 1000UL;
    if (bar != 0)
        *bar = beats / meter + 1UL;
    if (beat != 0)
        *beat = (beats % meter) + 1UL;
}

void mia_clock_from_anchor(MiaClockPos *pos,
    unsigned long anchor_mb,
    unsigned long long anchor_us,
    unsigned long long now,
    unsigned int tempo,
    long nudge_us,
    int running)
{
    unsigned long long t;
    long long delta;
    unsigned long long prod;
    unsigned long long whole;
    unsigned long long frac;

    pos->err = 0;
    if (!running || tempo == 0) {
        pos->mb_q16 = (unsigned long long)anchor_mb << 16;
        return;
    }
    t = now;
    if (nudge_us > 0) {
        if (t <= (unsigned long long)nudge_us)
            t = 0;
        else
            t -= (unsigned long long)nudge_us;
    } else if (nudge_us < 0) {
        t += (unsigned long long)(-(long long)nudge_us);
    }
    /* Same signed subtraction jam_predict_raw uses. */
    delta = (long long)(t - anchor_us);
    if (delta < 0) {
        long long mb;

        mb = (long long)anchor_mb + (delta * (long long)tempo) / 6000000LL;
        if (mb < 0)
            mb = 0;
        pos->mb_q16 = (unsigned long long)mb << 16;
        return;
    }
    prod = (unsigned long long)delta * (unsigned long long)tempo;
    whole = (unsigned long long)anchor_mb + prod / 6000000ULL;
    frac = ((prod % 6000000ULL) << 16) / 6000000ULL;
    pos->mb_q16 = (whole << 16) + frac;
}

void mia_make_noise(short *dst, int frames)
{
    unsigned int state;
    int i;
    long sum;
    long mean;
    int pass;

    state = 1u;
    sum = 0;
    for (i = 0; i < frames; i++) {
        unsigned int u;

        state = state * 1664525u + 1013904223u;
        u = state >> 16;
        dst[i] = (short)((int)u - 32768);
        sum += dst[i];
    }
    if (frames < 1)
        return;
    mean = sum / frames;
    if (mean == 0)
        return;
    for (pass = 0; pass < frames; pass++) {
        long v;

        v = (long)dst[pass] - mean;
        if (v > 32767)
            v = 32767;
        if (v < -32767)
            v = -32767;
        dst[pass] = (short)v;
    }
}

static void set_err(char *err, int errLen, const char *msg)
{
    int i;

    if (err == 0 || errLen < 1)
        return;
    i = 0;
    while (msg[i] != 0 && i < errLen - 1) {
        err[i] = msg[i];
        i++;
    }
    err[i] = 0;
}

static unsigned short rd_le16(const unsigned char *p)
{
    return (unsigned short)(p[0] | ((unsigned short)p[1] << 8));
}

static unsigned long rd_le32(const unsigned char *p)
{
    return (unsigned long)p[0]
        | ((unsigned long)p[1] << 8)
        | ((unsigned long)p[2] << 16)
        | ((unsigned long)p[3] << 24);
}

static int sample_span(int ch)
{
    return ch >= 2 ? 2 : 1;
}

int mia_note_from_name(const char *name)
{
    int i;
    int best;

    best = 0;
    if (name == 0)
        return 0;
    for (i = 0; name[i] != 0; i++) {
        int c;
        int pc;
        int acc;
        int j;
        int oct;
        int note;
        int prev;

        c = name[i];
        if (c >= 'A' && c <= 'Z')
            c = c - 'A' + 'a';
        pc = -1;
        if (c == 'c')
            pc = 0;
        else if (c == 'd')
            pc = 2;
        else if (c == 'e')
            pc = 4;
        else if (c == 'f')
            pc = 5;
        else if (c == 'g')
            pc = 7;
        else if (c == 'a')
            pc = 9;
        else if (c == 'b')
            pc = 11;
        if (pc < 0)
            continue;
        if (i > 0) {
            prev = name[i - 1];
            if ((prev >= 'A' && prev <= 'Z') || (prev >= 'a' && prev <= 'z'))
                continue;
        }
        j = i + 1;
        acc = 0;
        if (name[j] == '#') {
            acc = 1;
            j++;
        } else if (name[j] == 'b' || name[j] == 'B') {
            int n;

            n = name[j + 1];
            if ((n >= '0' && n <= '9') || n == '-') {
                acc = -1;
                j++;
            }
        }
        if (name[j] == '-' && name[j + 1] == '1'
                && (name[j + 2] < '0' || name[j + 2] > '9')) {
            note = pc + acc;
            if (note < 1)
                note = 1;
            if (note > 127)
                note = 127;
            best = note;
            i = j + 1;
            continue;
        }
        if (name[j] < '0' || name[j] > '9')
            continue;
        if (name[j + 1] >= '0' && name[j + 1] <= '9')
            continue;
        oct = name[j] - '0';
        note = (oct + 1) * 12 + pc + acc;
        if (note < 1 || note > 127)
            continue;
        best = note;
        i = j;
    }
    return best;
}

static int zones_live(const MiaZone *z)
{
    int i;

    if (z == 0)
        return 0;
    for (i = 0; i < MIA_ZONES; i++) {
        if (z[i].sample != 0 && z[i].sampleFrames != 0 && z[i].lo >= 1 && z[i].lo <= z[i].hi)
            return 1;
    }
    return 0;
}

/* Narrowest span wins. A later slot wins when two spans are the same width. */
static int zone_match(const MiaZone *z, int note)
{
    int i;
    int best;
    int bestSpan;

    best = -1;
    bestSpan = 999;
    if (z == 0 || note < 1 || note > 127)
        return -1;
    for (i = 0; i < MIA_ZONES; i++) {
        int span;

        if (z[i].sample == 0 || z[i].sampleFrames == 0 || z[i].lo < 1)
            continue;
        if (note < (int)z[i].lo || note > (int)z[i].hi)
            continue;
        span = (int)z[i].hi - (int)z[i].lo;
        if (best < 0 || span < bestSpan || (span == bestSpan && i > best)) {
            best = i;
            bestSpan = span;
        }
    }
    return best;
}

static void bind_zone(MiaEngine *e, MiaVoice *v, int note,
    const short **sample, unsigned long *frames)
{
    const MiaChannel *ch;
    const MiaKit *kit;
    const MiaZone *bank;
    int home;
    int idx;
    int bankId;

    if (v == 0)
        return;
    v->zoneBank = 0;
    v->zoneSlot = 0;
    v->wavDrum = 0;
    v->wavRoot = 0;
    if (e == 0 || e->song == 0)
        return;
    home = v->home;
    if (home < 0 || home >= MIA_CHANNELS)
        return;
    ch = &e->song->ch[home];
    kit = &e->song->kit[v->scene < MIA_SCENES ? v->scene : 0][home];
    bank = 0;
    bankId = 0;
    if (kit->instrument == MIA_WAV && zones_live(kit->zone)) {
        bank = kit->zone;
        bankId = 2;
    } else if (zones_live(ch->zone)
            && !(kit->instrument == MIA_WAV && kit->sample != 0)) {
        bank = ch->zone;
        bankId = 1;
    }
    if (bank == 0)
        return;
    idx = zone_match(bank, note);
    if (idx < 0)
        return;
    v->zoneBank = (unsigned char)bankId;
    v->zoneSlot = (unsigned char)idx;
    v->wavDrum = (bank[idx].lo == bank[idx].hi) ? 1 : 0;
    v->wavRoot = bank[idx].root;
    if (sample != 0)
        *sample = bank[idx].sample;
    if (frames != 0)
        *frames = bank[idx].sampleFrames;
}

int mia_wav_decode(const unsigned char *bytes, long size,
    short *dst, long dstCap, long *outFrames, int *outChans,
    char *err, int errLen)
{
    long pos;
    int channels;
    long rate;
    int bits;
    int haveFmt;
    long dataPos;
    long dataBytes;
    long frames;
    long i;
    long o;

    if (outFrames != 0)
        *outFrames = 0;
    if (outChans != 0)
        *outChans = 1;
    set_err(err, errLen, "");
    if (bytes == 0 || size < 44 || dst == 0 || dstCap < 1) {
        set_err(err, errLen, "Not a wav");
        return 1;
    }
    if (bytes[0] != 'R' || bytes[1] != 'I' || bytes[2] != 'F' || bytes[3] != 'F'
        || bytes[8] != 'W' || bytes[9] != 'A' || bytes[10] != 'V' || bytes[11] != 'E') {
        set_err(err, errLen, "Not a wav");
        return 1;
    }
    channels = 0;
    rate = 0;
    bits = 0;
    haveFmt = 0;
    dataPos = -1;
    dataBytes = 0;
    pos = 12;
    while (pos + 8 <= size) {
        unsigned long id;
        unsigned long chunk;
        long next;

        id = ((unsigned long)bytes[pos] << 24)
            | ((unsigned long)bytes[pos + 1] << 16)
            | ((unsigned long)bytes[pos + 2] << 8)
            | (unsigned long)bytes[pos + 3];
        chunk = rd_le32(bytes + pos + 4);
        pos += 8;
        if (chunk > (unsigned long)(size - pos))
            chunk = (unsigned long)(size - pos);
        next = pos + (long)chunk;
        if (next > size)
            next = size;
        if (id == 0x666D7420UL && chunk >= 16) { /* 'fmt ' */
            unsigned short format;

            format = rd_le16(bytes + pos);
            channels = (int)rd_le16(bytes + pos + 2);
            rate = (long)rd_le32(bytes + pos + 4);
            bits = (int)rd_le16(bytes + pos + 14);
            haveFmt = 1;
            if (format != 1) {
                set_err(err, errLen, "Wav must be PCM");
                return 2;
            }
        } else if (id == 0x64617461UL) { /* 'data' */
            dataPos = pos;
            dataBytes = (long)chunk;
        }
        pos = next;
        if (pos & 1L)
            pos++;
    }
    if (!haveFmt || dataPos < 0 || channels < 1) {
        set_err(err, errLen, "Wav is missing data");
        return 4;
    }
    if (bits != 16) {
        set_err(err, errLen, "Need 16-bit wav");
        return 2;
    }
    if (rate != MIA_RATE) {
        set_err(err, errLen, "Need 44.1 kHz wav");
        return 3;
    }
    if (channels > 2) {
        set_err(err, errLen, "Need mono or stereo");
        return 2;
    }
    frames = dataBytes / (2L * (long)channels);
    if (frames < 1) {
        set_err(err, errLen, "Wav is empty");
        return 4;
    }
    if (frames > dstCap)
        frames = dstCap;
    o = 0;
    i = 0;
    while (o < frames) {
        long base;
        short s;

        base = dataPos + i;
        if (base + 2 > size)
            break;
        if (channels == 1) {
            s = (short)rd_le16(bytes + base);
            dst[o] = s;
            i += 2;
        } else {
            long l;
            long r;

            if (base + 4 > size)
                break;
            l = (short)rd_le16(bytes + base);
            r = (short)rd_le16(bytes + base + 2);
            dst[o * 2] = (short)l;
            dst[o * 2 + 1] = (short)r;
            i += 4;
        }
        o++;
    }
    if (o < 1) {
        set_err(err, errLen, "Wav is empty");
        return 4;
    }
    if (outFrames != 0)
        *outFrames = o;
    if (outChans != 0)
        *outChans = channels >= 2 ? 2 : 1;
    return 0;
}

static void voice_clear(MiaVoice *v)
{
    memset(v, 0, sizeof(*v));
    v->curNoteQ8 = 60 * 256;
    v->curPan = 128;
    v->lifeLeft = -1;
    v->slideArm = -1;
    v->soundRow = -1;
    v->susEnv = 32767;
}

static void init_lfo(MiaLfo *lfo, int index)
{
    lfo->shape = MIA_LFO_SINE;
    lfo->mode = MIA_LFO_BAR;
    lfo->dest = (unsigned char)(index % MIA_DEST_COUNT);
    lfo->depth = 0;
    lfo->track = (unsigned char)(index % MIA_CHANNELS);
    lfo->ms = 500;
    lfo->barsQ = 64;
}

static void init_env(MiaEnv *env, int index)
{
    env->track = (unsigned char)(index % MIA_CHANNELS);
    env->dest = MIA_DEST_VOL;
    env->depth = 0;
    env->atkMs = 10;
    env->decMs = 0;
    env->susLvl = 255;
    env->relMs = 200;
}

static void init_kit_lfo(MiaLfo *lfo, int channel)
{
    lfo->shape = MIA_LFO_SINE;
    lfo->mode = MIA_LFO_BAR;
    lfo->dest = MIA_DEST_PITCH;
    lfo->depth = 0;
    lfo->track = (unsigned char)channel;
    lfo->ms = 500;
    lfo->barsQ = 64;
}

static void init_kit_env(MiaEnv *env, int channel)
{
    env->track = (unsigned char)channel;
    env->dest = MIA_DEST_VOL;
    env->depth = 0;
    env->atkMs = 10;
    env->decMs = 0;
    env->susLvl = 255;
    env->relMs = 200;
}

/* Each track's kit is its instrument. An unused kit takes the channel's sound.
   Every scene has its own copy, so editing one scene leaves the others. */
static void adopt_track_kits(MiaSong *song)
{
    int s;
    int i;
    int n;

    for (s = 0; s < MIA_SCENES; s++) {
    for (i = 0; i < MIA_CHANNELS && i < MIA_KITS; i++) {
        MiaKit *kit;
        MiaChannel *ch;

        kit = &song->kit[s][i];
        ch = &song->ch[i];
        if (!kit->used) {
            kit->instrument = ch->instrument;
            kit->tune = ch->tune;
            kit->filt = ch->instFilt;
            kit->cut = ch->instCut < 20 ? 1000 : ch->instCut;
            kit->voices = ch->voices < 1 ? (unsigned char)MIA_POLY : ch->voices;
            kit->adsrA = ch->adsrA;
            kit->adsrD = ch->adsrD;
            kit->adsrS = ch->adsrS ? ch->adsrS : 255;
            kit->adsrR = ch->adsrR;
        }
        kit->used = 1;
        for (n = 0; n < MIA_KIT_LFOS; n++) {
            if (kit->lfo[n].ms == 0 && kit->lfo[n].barsQ == 0)
                init_kit_lfo(&kit->lfo[n], i);
        }
        for (n = 0; n < MIA_KIT_ENVS; n++) {
            if (kit->env[n].atkMs == 0 && kit->env[n].decMs == 0
                    && kit->env[n].relMs == 0 && kit->env[n].susLvl == 0
                    && kit->env[n].depth == 0)
                init_kit_env(&kit->env[n], i);
        }
    }
    }
}

static void blank_patterns(MiaChannel *ch)
{
    int p;

    for (p = 0; p < MIA_PATTERNS; p++) {
        if (ch->pat[p].length < 1)
            ch->pat[p].length = 16;
    }
}

void mia_song_init(MiaSong *song)
{
    int i;
    int p;
    int g;

    memset(song, 0, sizeof(*song));
    song->master = 230;         /* 0.90 on the 0.00..1.00 fader */
    song->slideMs = 0;
    song->tempo = 6000;
    for (g = 0; g < MIA_GROUPS; g++)
        song->groupPoly[g] = 1;
    for (i = 0; i < MIA_SCENES; i++) {
        song->sceneTempo[i] = song->tempo;
        for (p = 0; p < MIA_CHANNELS; p++)
            song->scenePat[i][p] = (unsigned char)i;
    }
    for (i = 0; i < MIA_CHANNELS; i++) {
        song->ch[i].divIndex = MIA_DIV_4_1;
        song->ch[i].instrument = (unsigned char)(i % 4);
        song->ch[i].mixVol = 255;
        song->ch[i].mixPan = 128;
        song->ch[i].instCut = 1000;
        song->ch[i].nextPat = MIA_PAT_NONE;
        song->ch[i].voices = MIA_POLY;
        song->ch[i].adsrS = 255;
        song->ch[i].adsrR = 5000;
        song->ch[i].chainLeft = 0;
        for (p = 0; p < MIA_PATTERNS; p++)
            song->ch[i].pat[p].length = 16;
    }
    for (p = 0; p < MIA_SCENES; p++) {
        for (i = 0; i < MIA_KITS; i++) {
            song->kit[p][i].voices = MIA_POLY;
            song->kit[p][i].adsrS = 255;
            song->kit[p][i].cut = 1000;
            song->kit[p][i].choDelay = 96;
            song->kit[p][i].choDepth = 150;
            song->kit[p][i].choSpeed = 64;
            song->kit[p][i].choMix = 128;
            song->kit[p][i].choFb = 32;
            song->kit[p][i].choWidth = 210;
            song->kit[p][i].dlyMs = 250;
            song->kit[p][i].dlyFb = 80;
            song->kit[p][i].dlyMix = 128;
            song->kit[p][i].wavRoot = 60;
        }
    }
    for (i = 0; i < MIA_LFOS; i++)
        init_lfo(&song->lfo[i], i);
    for (i = 0; i < MIA_ENVS; i++)
        init_env(&song->env[i], i);
    adopt_track_kits(song);
}

void mia_engine_init(MiaEngine *e, MiaSong *song, const short *noise)
{
    int i;

    memset(e, 0, sizeof(*e));
    e->song = song;
    e->noise = noise;
    e->masterByte = song->master;
    e->masterCur = mia_audio_gain(song->master);
    e->mixScene = (int)song->curScene;
    if (e->mixScene < 0 || e->mixScene >= MIA_SCENES)
        e->mixScene = 0;
    e->levelDb10 = -10000;
    for (i = 0; i < MIA_CHANNELS; i++) {
        int p;
        int s;

        voice_clear(&e->voice[i]);
        e->voice[i].home = i;
        for (p = 0; p < MIA_POLY - 1; p++) {
            voice_clear(&e->poly[i][p]);
            e->poly[i][p].home = i;
        }
        e->chLevelDb10[i] = -10000;
        e->mixVolCur[i] = song->ch[i].mixVol;
        e->mixPanCur[i] = song->ch[i].mixPan;
        e->scCur[i] = 256;
        for (s = 0; s < MIA_SCENES; s++) {
            e->choPhase[s][i][0] = 0x00000000u;
            e->choPhase[s][i][1] = 0x2AAAAAAAu;
            e->choPhase[s][i][2] = 0x55555555u;
            e->choPhase[s][i][3] = 0x80000000u;
            e->choPhase[s][i][4] = 0xAAAAAAABu;
            e->choPhase[s][i][5] = 0xD5555555u;
        }
    }
}

/* Move cur toward tgt by at most step. A one-sample jump in level is a click. */
static long approach(long cur, long tgt, long step)
{
    if (step < 1)
        step = 1;
    if (cur < tgt) {
        cur += step;
        if (cur > tgt)
            cur = tgt;
    } else if (cur > tgt) {
        cur -= step;
        if (cur < tgt)
            cur = tgt;
    }
    return cur;
}

int mia_hz_from_note(int note)
{
    if (note < 1 || note > 127)
        return 0;
    return (int)(((unsigned long long)mia_phase_inc[note] * 44100ULL + 2147483648ULL) >> 32);
}

long mia_note_q8_from_hz(int hz)
{
    unsigned int target;
    int n;
    unsigned int a;
    unsigned int b;
    int frac;

    if (hz < 1)
        hz = 1;
    if (hz > 20000)
        hz = 20000;
    target = (unsigned int)(((unsigned long long)hz << 32) / 44100ULL);
    n = 0;
    while (n < 127 && mia_phase_inc[n + 1] <= target)
        n++;
    a = mia_phase_inc[n];
    b = (n < 127) ? mia_phase_inc[n + 1] : a;
    frac = 0;
    if (b > a)
        frac = (int)(((unsigned long long)(target - a) * 256ULL) / (unsigned long long)(b - a));
    if (frac < 0)
        frac = 0;
    if (frac > 255)
        frac = 255;
    return (long)n * 256 + frac;
}

static const MiaPattern *play_pat(const MiaChannel *ch)
{
    int p;

    p = (int)ch->playPat;
    if (p < 0 || p >= MIA_PATTERNS)
        p = 0;
    return &ch->pat[p];
}

static int play_len(const MiaChannel *ch)
{
    int n;

    n = (int)play_pat(ch)->length;
    if (n < 1)
        n = 1;
    if (n > MIA_MAX_ROWS)
        n = MIA_MAX_ROWS;
    return n;
}

static int loop_bounds(const MiaChannel *ch, int length, int *lo, int *hi)
{
    int a;
    int b;

    if (ch == 0 || !ch->loopOn || (int)ch->playPat != (int)ch->loopPat)
        return 0;
    if (length < 1)
        length = 1;
    a = (int)ch->loopLo;
    b = (int)ch->loopHi;
    if (a < 0)
        a = 0;
    if (b < 0)
        b = 0;
    if (a >= length)
        a = length - 1;
    if (b >= length)
        b = length - 1;
    if (a > b) {
        int t;

        t = a;
        a = b;
        b = t;
    }
    *lo = a;
    *hi = b;
    return 1;
}

static unsigned long pat_row(const MiaChannel *ch, unsigned long step, int length)
{
    unsigned long rel;
    int lo;
    int hi;
    int span;

    if (length < 1)
        length = 1;
    if (step >= ch->patOrigin)
        rel = step - ch->patOrigin;
    else
        rel = step;
    if (loop_bounds(ch, length, &lo, &hi)) {
        span = hi - lo + 1;
        if (span < 1)
            span = 1;
        return (unsigned long)lo + (rel % (unsigned long)span);
    }
    return rel % (unsigned long)length;
}

unsigned long mia_heard_row(const MiaChannel *ch, unsigned long step)
{
    if (ch == 0)
        return 0;
    return pat_row(ch, step, play_len(ch));
}

static int cmd_slot(const MiaStep *st, int kind, int *arg)
{
    int i;

    for (i = 0; i < MIA_CMDS; i++) {
        if (st->cmd[i] == (unsigned char)kind) {
            if (arg != 0)
                *arg = (int)st->cmdArg[i];
            return i;
        }
    }
    return -1;
}

static void copy_step(MiaStep *dst, const MiaPattern *pat, unsigned long row)
{
    const MiaStep *s;
    int i;

    if (row >= MIA_MAX_ROWS)
        row = 0;
    s = &pat->step[row];
    dst->note = s->note;
    dst->amp = s->amp;
    dst->pan = s->pan;
    dst->p4 = s->p4;
    dst->atk = s->atk;
    dst->sus = s->sus;
    dst->dur = s->dur;
    dst->hz = s->hz;
    for (i = 0; i < MIA_CMDS; i++) {
        dst->cmd[i] = s->cmd[i];
        dst->cmdArg[i] = s->cmdArg[i];
    }
    dst->filt = s->filt;
    dst->cut = s->cut;
    dst->chord[0] = s->chord[0];
    dst->chord[1] = s->chord[1];
}

static int clamp_scene(int scene)
{
    if (scene < 0 || scene >= MIA_SCENES)
        return 0;
    return scene;
}

/* The scene whose patterns and mute are live. A queued scene waits here. */
static int playing_scene(const MiaEngine *e)
{
    if (e == 0)
        return 0;
    return clamp_scene(e->mixScene);
}

static const MiaKit *active_kit(const MiaSong *song, const MiaChannel *ch, int scene)
{
    int i;

    if (song == 0 || ch == 0)
        return 0;
    i = (int)(ch - song->ch);
    if (i < 0 || i >= MIA_CHANNELS || i >= MIA_KITS)
        return 0;
    return &song->kit[clamp_scene(scene)][i];
}

static MiaLfo *play_lfo(MiaSong *song, int scene, int id)
{
    int ch;
    int n;

    ch = id / MIA_KIT_LFOS;
    n = id % MIA_KIT_LFOS;
    if (ch < 0 || ch >= MIA_CHANNELS)
        ch = 0;
    if (n < 0 || n >= MIA_KIT_LFOS)
        n = 0;
    return &song->kit[clamp_scene(scene)][ch].lfo[n];
}

static MiaEnv *play_env(MiaSong *song, int scene, int id)
{
    int ch;
    int n;

    ch = id / MIA_KIT_ENVS;
    n = id % MIA_KIT_ENVS;
    if (ch < 0 || ch >= MIA_CHANNELS)
        ch = 0;
    if (n < 0 || n >= MIA_KIT_ENVS)
        n = 0;
    return &song->kit[clamp_scene(scene)][ch].env[n];
}

static int tone_voices(const MiaSong *song, const MiaChannel *ch, int scene)
{
    const MiaKit *kit;
    int n;

    kit = active_kit(song, ch, scene);
    n = kit ? (int)kit->voices : (int)ch->voices;
    if (n < 1)
        n = 1;
    if (n > MIA_POLY)
        n = MIA_POLY;
    return n;
}

static long with_tune(const MiaSong *song, const MiaChannel *ch, long noteQ8, int scene)
{
    const MiaKit *kit;
    long t;
    int semis;

    kit = active_kit(song, ch, scene);
    semis = kit ? (int)kit->tune : (int)ch->tune;
    t = noteQ8 + (long)semis * 256L;
    if (t < 256)
        t = 256;
    if (t > 127L * 256L + 255L)
        t = 127L * 256L + 255L;
    return t;
}

static void hear_filter(MiaVoice *v, const MiaSong *song, const MiaChannel *ch, const MiaStep *st)
{
    const MiaKit *kit;
    int mode;
    int hz;

    mode = (int)st->filt;
    hz = (int)st->cut;
    if (mode != 1 && mode != 2) {
        kit = active_kit(song, ch, (int)v->scene);
        if (kit != 0) {
            mode = (int)kit->filt;
            hz = (int)kit->cut;
        } else {
            mode = (int)ch->instFilt;
            hz = (int)ch->instCut;
        }
    }
    if (mode != 1 && mode != 2) {
        v->curFilt = 0;
        v->curCut = 0;
        return;
    }
    if (hz < 0)
        hz = 0;
    if (hz > 22050)
        hz = 22050;
    v->curFilt = mode;
    v->curCut = hz;
}

static void begin_glide(MiaVoice *v, long noteQ8, long amp, long pan, long p4, int samples)
{
    if (samples < 1 || !v->sounded) {
        v->curNoteQ8 = noteQ8;
        v->curAmp = amp;
        v->curPan = pan;
        v->curP4 = p4;
        v->slideLeft = 0;
        v->slideTotal = 0;
        v->sounded = 1;
        return;
    }
    v->fromNote = v->curNoteQ8;
    v->fromAmp = v->curAmp;
    v->fromPan = v->curPan;
    v->fromP4 = v->curP4;
    v->tgtNote = noteQ8;
    v->tgtAmp = amp;
    v->tgtPan = pan;
    v->tgtP4 = p4;
    v->slideLeft = samples;
    v->slideTotal = samples;
}

static void begin_release(MiaVoice *v, long samples)
{
    if (!v->alive || v->releasing)
        return;
    if (samples < 1)
        samples = 1;
    v->releasing = 1;
    v->releaseFrom = v->env;
    if (v->releaseFrom < 0)
        v->releaseFrom = 0;
    v->releaseLeft = samples;
    v->releaseTotal = samples;
    /* Q8 countdown. A long long divide here stays at full level on the
       sound interrupt, so the sustain never gets quieter. */
    v->fadeAcc = v->releaseFrom << 8;
    v->fadeStep = 1;
    if (samples > 0)
        v->fadeStep = v->fadeAcc / samples;
    if (v->fadeStep < 1)
        v->fadeStep = 1;
}

static void start_release(MiaVoice *v)
{
    begin_release(v, MIA_RELEASE_SAMPLES);
}

static void start_fade(MiaVoice *v)
{
    if (v->fadeHold) {
        v->lifeLeft = -1;
        return;
    }
    begin_release(v, v->fadeSamples);
}

static int slide_samples(const MiaSong *song)
{
    int ms;

    ms = (int)song->slideMs;
    if (ms < 0)
        ms = 0;
    if (ms > 2000)
        ms = 2000;
    return (int)(((long)ms * MIA_RATE) / 1000L);
}

static unsigned char bend_byte(unsigned char base, int offset)
{
    if (offset == 0)
        return base;
    return (unsigned char)clamp_byte((long)base + offset);
}

static void env_note_on(MiaEngine *e, int scene, int channel);

static void choke_group(MiaEngine *e, int self)
{
    int g;
    int poly;
    int i;
    int n;
    int victim;
    unsigned long oldest;

    if (self < 0 || self >= MIA_CHANNELS)
        return;
    g = (int)e->song->ch[self].muteGroup;
    if (g < 1 || g > MIA_GROUPS)
        return;
    poly = (int)e->song->groupPoly[g - 1];
    if (poly < 1)
        poly = 1;
    if (poly > MIA_CHANNELS)
        poly = MIA_CHANNELS;
    for (;;) {
        MiaVoice *slot;
        MiaVoice *oldVoice;
        int p;

        n = 0;
        victim = -1;
        oldVoice = 0;
        oldest = ~0UL;
        for (i = 0; i < MIA_CHANNELS; i++) {
            if ((int)e->song->ch[i].muteGroup != g)
                continue;
            for (p = 0; p < MIA_POLY; p++) {
                if (p == 0)
                    slot = &e->voice[i];
                else
                    slot = &e->poly[i][p - 1];
                if (!slot->alive || slot->releasing || slot->tail)
                    continue;
                n++;
                if (i == self && slot->born == e->bornSeq)
                    continue;
                if (oldVoice == 0 || slot->born < oldest) {
                    oldest = slot->born;
                    oldVoice = slot;
                    victim = i;
                }
            }
        }
        if (n <= poly || oldVoice == 0)
            break;
        (void)victim;
        start_release(oldVoice);
    }
}

static void arm_adsr(MiaEngine *e, MiaVoice *v)
{
    const MiaChannel *ch;
    const MiaKit *kit;
    int aMs;
    int dMs;
    int sLvl;
    int rMs;
    int atk;

    if (v->home < 0 || v->home >= MIA_CHANNELS)
        return;
    ch = &e->song->ch[v->home];
    kit = active_kit(e->song, ch, (int)v->scene);
    if (kit != 0) {
        aMs = (int)kit->adsrA;
        dMs = (int)kit->adsrD;
        sLvl = (int)kit->adsrS;
        rMs = (int)kit->adsrR;
    } else {
        aMs = (int)ch->adsrA;
        dMs = (int)ch->adsrD;
        sLvl = (int)ch->adsrS;
        rMs = (int)ch->adsrR;
    }
    if (aMs == 0 && dMs == 0 && rMs == 0 && sLvl >= 255) {
        v->susEnv = 32767;
        v->decayLeft = 0;
        v->decayTotal = 0;
        return;
    }
    if (sLvl < 0)
        sLvl = 0;
    if (sLvl > 255)
        sLvl = 255;
    v->susEnv = (long)sLvl * 32767L / 255L;
    if (aMs > 0) {
        atk = samples_from_ms(aMs);
        v->attackTotal = atk;
        v->attackLeft = atk;
        v->env = (atk <= 0) ? 32767 : 0;
    }
    if (dMs > 0 && v->susEnv < 32767) {
        v->decayTotal = samples_from_ms(dMs);
        if (v->decayTotal < 1)
            v->decayTotal = 1;
        v->decayLeft = v->decayTotal;
    } else {
        v->decayLeft = 0;
        v->decayTotal = 0;
    }
    if (rMs > 0) {
        v->fadeHold = 0;
        v->fadeSamples = samples_from_ms(rMs);
    }
}

static void apply_row(MiaEngine *e, MiaVoice *v, const MiaStep *st, int inst,
    const short *sample, unsigned long sampleFrames,
    int atkOff, int susOff, int durOff, int p4Off, int row)
{
    int slide;
    int n;
    long noteQ8;
    int susMs;
    int durMs;
    int sus;
    int atk;
    int gate;
    unsigned char atkB;

    if (st->note == MIA_NOTE_TIE) {
        if (!v->sounded || !v->alive)
            return;
        v->soundRow = row;
        begin_glide(v, v->curNoteQ8, st->amp, st->pan, st->p4, slide_samples(e->song));
        return;
    }
    if (st->note == MIA_NOTE_REST) {
        /* A timed duration keeps the instrument through later rows.
           Noise keeps looping until that time is up. A rest only lets
           the key up when duration was holding, and sustain is the fade. */
        if (!v->alive || v->releasing || v->lifeLeft > 0)
            return;
        if (v->fadeHold) {
            v->fadeHold = 0;
            v->fadeSamples = MIA_RELEASE_SAMPLES;
        }
        start_fade(v);
        return;
    }
    n = st->note;
    if (n > 127)
        n = 127;
    if (inst != MIA_NOISE && st->hz > 0)
        noteQ8 = mia_note_q8_from_hz((int)st->hz);
    else
        noteQ8 = (long)n * 256;
    v->scene = (unsigned char)playing_scene(e);
    noteQ8 = with_tune(e->song, &e->song->ch[v->home], noteQ8, (int)v->scene);
    slide = slide_samples(e->song);
    v->soundRow = row;
    v->slideArm = -1;
    begin_glide(v, noteQ8, st->amp, st->pan, st->p4, slide);
    v->inst = inst;
    v->tail = 0;
    v->alive = 1;
    v->releasing = 0;
    v->releaseLeft = 0;
    v->releaseTotal = 0;
    v->phase = 0;
    atkB = bend_byte(st->atk, atkOff);
    susMs = bend_gate(st->sus, susOff, MIA_SUS_MAX_MS);
    durMs = bend_gate(st->dur, durOff, MIA_DUR_MAX_MS);
    atk = mia_attack_samples(atkB);
    v->attackTotal = atk;
    v->attackLeft = atk;
    if (atk <= 0)
        v->env = 32767;
    else
        v->env = 0;
    if (susMs < 0)
        sus = -1;
    else
        sus = samples_from_ms(susMs);
    if (sus < 0) {
        v->fadeHold = 1;
        v->fadeSamples = 0;
    } else {
        v->fadeHold = 0;
        v->fadeSamples = sus;
    }
    if (durMs < 0)
        gate = -1;
    else
        gate = samples_from_ms(durMs);
    v->lifeLeft = gate;
    if (inst == MIA_NOISE) {
        v->pos = 0;
        v->shLeft = 0;
    }
    if (inst == MIA_WAV)
        bind_zone(e, v, n, &sample, &sampleFrames);
    if (inst == MIA_WAV) {
        if (sample == 0 || sampleFrames == 0) {
            v->alive = 0;
            v->env = 0;
            return;
        }
        v->pos = (unsigned long long)mia_wav_start_index(sampleFrames,
            bend_byte(st->p4, p4Off)) << 16;
    }
    {
        int channel;

        channel = v->home;
        if (channel < 0 || channel >= MIA_CHANNELS)
            channel = 0;
        e->bornSeq += 1;
        v->born = e->bornSeq;
        hear_filter(v, e->song, &e->song->ch[channel], st);
        arm_adsr(e, v);
        env_note_on(e, (int)v->scene, channel);
        choke_group(e, channel);
    }
}

static void tick_glide(MiaVoice *v)
{
    long done;

    if (v->slideLeft <= 0)
        return;
    done = v->slideTotal - v->slideLeft;
    v->curNoteQ8 = lerp(v->fromNote, v->tgtNote, done, v->slideTotal);
    v->curAmp = lerp(v->fromAmp, v->tgtAmp, done, v->slideTotal);
    v->curPan = lerp(v->fromPan, v->tgtPan, done, v->slideTotal);
    v->curP4 = lerp(v->fromP4, v->tgtP4, done, v->slideTotal);
    v->slideLeft--;
    if (v->slideLeft <= 0) {
        v->curNoteQ8 = v->tgtNote;
        v->curAmp = v->tgtAmp;
        v->curPan = v->tgtPan;
        v->curP4 = v->tgtP4;
    }
}

static void tick_env(MiaVoice *v)
{
    if (v->releasing) {
        long lin;

        if (v->releaseLeft <= 0 || v->fadeAcc <= 0) {
            v->env = 0;
            v->alive = 0;
            return;
        }
        lin = v->fadeAcc >> 8;
        if (lin > 32767)
            lin = 32767;
        /* Square the ramp so the level is obviously falling the whole
           time, instead of sitting near full and then stopping. */
        v->env = (lin * lin) / 32767L;
        v->fadeAcc -= v->fadeStep;
        if (v->fadeAcc < 0)
            v->fadeAcc = 0;
        v->releaseLeft--;
        if (v->releaseLeft <= 0) {
            v->env = 0;
            v->alive = 0;
        }
        return;
    }
    if (!v->alive)
        return;
    if (v->attackLeft > 0) {
        long done;

        done = v->attackTotal - v->attackLeft;
        if (v->attackTotal > 0)
            v->env = (long)((32767L * done) / v->attackTotal);
        v->attackLeft--;
        if (v->attackLeft <= 0)
            v->env = 32767;
        return;
    }
    if (v->decayLeft > 0) {
        long done;
        long span;

        done = v->decayTotal - v->decayLeft;
        span = 32767L - v->susEnv;
        if (v->decayTotal < 1)
            v->env = v->susEnv;
        else
            v->env = 32767L - (span * done) / v->decayTotal;
        v->decayLeft--;
        if (v->decayLeft <= 0)
            v->env = v->susEnv;
        return;
    }
    /* Duration is the hold after the attack, like the key staying down.
       Sustain starts only once that hold is over. */
    v->env = v->susEnv;
    if (v->lifeLeft > 0) {
        v->lifeLeft--;
        if (v->lifeLeft == 0)
            start_fade(v);
    }
}

static unsigned int phase_inc_of(long noteQ8)
{
    int n;
    int frac;
    unsigned int a;
    unsigned int b;

    if (noteQ8 < 0)
        noteQ8 = 0;
    if (noteQ8 > 127 * 256)
        noteQ8 = 127 * 256;
    n = (int)(noteQ8 >> 8);
    frac = (int)(noteQ8 & 255);
    a = mia_phase_inc[n];
    if (n < 127)
        b = mia_phase_inc[n + 1];
    else
        b = a;
    return a + (unsigned int)(((unsigned long long)(b - a) * (unsigned int)frac) >> 8);
}

static int noise_hold_q8(long noteQ8)
{
    unsigned int top;
    unsigned int inc;
    unsigned int hold;

    if (noteQ8 >= 127 * 256)
        return 1;
    if (noteQ8 < 256)
        noteQ8 = 256;
    top = mia_phase_inc[127];
    inc = phase_inc_of(noteQ8);
    if (inc < 1)
        inc = 1;
    hold = (top + (inc / 2u)) / inc;
    if (hold < 1)
        hold = 1;
    if (hold > 16384u)
        hold = 16384u;
    return (int)hold;
}

static long sine_at(unsigned int phase)
{
    unsigned int i;
    unsigned int f;
    long a;
    long b;

    i = phase >> 22;
    f = (phase >> 14) & 255u;
    a = mia_sine[i & 1023u];
    b = mia_sine[(i + 1u) & 1023u];
    return a + ((b - a) * (long)f >> 8);
}

static long hold(MiaVoice *v, long osc)
{
    v->lastOsc = osc;
    v->lastOscR = osc;
    return osc;
}

static long wav_at(const short *sample, unsigned long frames, int span, int ear,
    unsigned long idx, unsigned int frac, unsigned long next)
{
    long a;
    long b;
    unsigned long ia;
    unsigned long ib;

    if (sample == 0 || frames == 0 || span < 1 || idx >= frames)
        return 0;
    if (ear < 0 || ear >= span)
        ear = 0;
    ia = idx * (unsigned long)span + (unsigned long)ear;
    a = sample[ia];
    if (next >= frames)
        b = a;
    else {
        ib = next * (unsigned long)span + (unsigned long)ear;
        b = sample[ib];
    }
    return a + (long)(((long long)(b - a) * (long long)frac) >> 16);
}

static unsigned long wav_point(unsigned long frames, unsigned short mark)
{
    if (frames == 0)
        return 0;
    if (mark > 10000)
        mark = 10000;
    return (unsigned long)(((unsigned long long)frames * (unsigned long)mark) / 10000ULL);
}

/* The fade-in uses the first xf samples of the loop, so a wrap lands
   just after them. A fade of 0 lands on the loop start. */
static unsigned long long wav_wrap(unsigned long long pos, unsigned long long startQ,
    unsigned long long endQ, unsigned long long fadeQ)
{
    unsigned long long span;
    unsigned long long over;
    unsigned long long land;

    if (pos < endQ)
        return pos;
    span = endQ - startQ;
    if (span == 0)
        return startQ;
    over = (pos - endQ) % span;
    land = startQ + fadeQ + over;
    if (land >= endQ)
        land = startQ + ((land - endQ) % span);
    return land;
}

static long render_osc(MiaEngine *e, MiaVoice *v, const short *sample,
    unsigned long sampleFrames, int sampleCh, long *rightOut)
{
    int p4;
    long osc;

    p4 = clamp_byte(v->curP4);
    if (v->inst == MIA_SINE) {
        long fundamental;
        long harmonic;
        unsigned int inc;

        fundamental = sine_at(v->phase);
        harmonic = sine_at(v->phase << 1);
        osc = (fundamental * (255 - p4) + harmonic * p4) / 255;
        inc = phase_inc_of(v->curNoteQ8);
        v->phase += inc;
        return hold(v, osc);
    }
    if (v->inst == MIA_SQUARE) {
        unsigned int width;
        unsigned int inc;

        width = square_width(p4);
        osc = (v->phase < width) ? 32767 : -32767;
        inc = phase_inc_of(v->curNoteQ8);
        v->phase += inc;
        return hold(v, osc);
    }
    if (v->inst == MIA_TABLE) {
        const short *tab;
        unsigned long long acc;
        unsigned int i;
        unsigned int frac;
        unsigned int inc;
        int which;
        long a;
        long b;

        which = 0;
        if (e->song != 0 && v->home >= 0 && v->home < MIA_KITS)
            which = (int)e->song->kit[clamp_scene((int)v->scene)][v->home].wtIndex;
        tab = mia_wt_samples(which);
        acc = (unsigned long long)v->phase * (unsigned long long)MIA_WT_LEN;
        i = (unsigned int)(acc >> 32);
        frac = (unsigned int)((acc >> 16) & 0xFFFFu);
        if (i >= (unsigned int)MIA_WT_LEN)
            i = 0;
        a = tab[i];
        b = tab[(i + 1u) % (unsigned int)MIA_WT_LEN];
        osc = a + (long)(((long long)(b - a) * (long long)frac) >> 16);
        inc = phase_inc_of(v->curNoteQ8);
        v->phase += inc;
        return hold(v, osc);
    }
    if (v->inst == MIA_NOISE) {
        unsigned int loop;
        unsigned long idx;
        int holdN;

        /* The window set by P4 loops for the whole note. The note is a
           sample and hold on that window: 127 takes a new sample every
           output sample, and lower notes hold each one longer. */
        if (e->noise == 0)
            return hold(v, 0);
        if (v->shLeft > 0) {
            v->shLeft--;
            return v->lastOsc;
        }
        loop = mia_loop_frames((unsigned int)p4);
        if (loop < 1)
            loop = 1;
        if (loop > (unsigned int)MIA_NOISE_FRAMES)
            loop = (unsigned int)MIA_NOISE_FRAMES;
        idx = (unsigned long)(v->pos >> 16);
        if (idx >= loop) {
            v->pos = 0;
            idx = 0;
        }
        osc = e->noise[idx];
        v->pos += 65536ULL;
        if ((v->pos >> 16) >= loop)
            v->pos = 0;
        holdN = noise_hold_q8(v->curNoteQ8);
        if (holdN > 1)
            v->shLeft = holdN - 1;
        return hold(v, osc);
    }
    /* A wav past its end keeps the last sample through the 5 ms fade.
       A loop jumps from the end point back to the start, and the
       crossfade blends those two edges. Stereo reads both ears from
       the same frame, then the position moves once. */
    if (sample == 0 || sampleFrames == 0) {
        start_release(v);
        if (rightOut != 0)
            *rightOut = v->lastOscR;
        return v->lastOsc;
    }
    {
        const MiaKit *kit;
        unsigned long lo;
        unsigned long hi;
        unsigned long xf;
        unsigned long idx;
        unsigned long next;
        unsigned int frac;
        unsigned int base;
        unsigned int inc;
        int root;
        int looping;
        int span;
        int ear;
        long pair[2];

        kit = 0;
        if (e->song != 0 && v->home >= 0 && v->home < MIA_KITS)
            kit = &e->song->kit[clamp_scene((int)v->scene)][v->home];
        root = 60;
        lo = 0;
        hi = 0;
        xf = 0;
        if (kit != 0) {
            if (kit->wavRoot >= 1 && kit->wavRoot <= 127)
                root = (int)kit->wavRoot;
            lo = wav_point(sampleFrames, kit->wavLoopLo);
            hi = wav_point(sampleFrames, kit->wavLoopHi);
            xf = (unsigned long)kit->wavFade * (unsigned long)MIA_RATE / 1000UL;
        }
        if (v->wavRoot >= 1 && v->wavRoot <= 127)
            root = (int)v->wavRoot;
        looping = hi > lo + 1UL;
        if (looping && xf > (hi - lo) / 2UL)
            xf = (hi - lo) / 2UL;
        if (looping)
            v->pos = wav_wrap(v->pos, (unsigned long long)lo << 16,
                (unsigned long long)hi << 16, (unsigned long long)xf << 16);
        idx = (unsigned long)(v->pos >> 16);
        frac = (unsigned int)(v->pos & 0xFFFFULL);
        if (!looping && idx >= sampleFrames) {
            start_release(v);
            if (rightOut != 0)
                *rightOut = v->lastOscR;
            return v->lastOsc;
        }
        if (looping && idx + 1UL >= hi)
            next = lo;
        else
            next = idx + 1UL;
        span = sample_span(sampleCh);
        pair[0] = 0;
        pair[1] = 0;
        for (ear = 0; ear < span; ear++) {
            long one;

            if (!looping && idx + 1UL >= sampleFrames) {
                long a;

                a = 0;
                if (idx < sampleFrames)
                    a = sample[idx * (unsigned long)span + (unsigned long)ear];
                one = a + (long)(((long long)(0 - a) * (long long)frac) >> 16);
            } else
                one = wav_at(sample, sampleFrames, span, ear, idx, frac, next);
            if (looping && xf > 0 && idx + xf >= hi) {
                unsigned long long fadeQ;
                unsigned long long along;
                unsigned long long head;
                long other;
                unsigned int t;

                fadeQ = (unsigned long long)xf << 16;
                along = v->pos - (((unsigned long long)hi << 16) - fadeQ);
                if (along < fadeQ) {
                    head = ((unsigned long long)lo << 16) + along;
                    other = wav_at(sample, sampleFrames, span, ear,
                        (unsigned long)(head >> 16),
                        (unsigned int)(head & 0xFFFFULL),
                        (unsigned long)(head >> 16) + 1UL);
                    t = (unsigned int)((along << 16) / fadeQ);
                    one = one + (long)(((long long)(other - one) * (long long)t) >> 16);
                }
            }
            pair[ear] = one;
        }
        osc = pair[0];
        if (span < 2)
            pair[1] = pair[0];
        base = mia_phase_inc[root];
        inc = phase_inc_of(v->curNoteQ8);
        /* A one-note sample is a drum. The key chooses it and does not retune it. */
        if (v->wavDrum)
            inc = base;
        if (base == 0)
            v->pos += 65536ULL;
        else
            v->pos += ((unsigned long long)inc << 16) / base;
        if (looping)
            v->pos = wav_wrap(v->pos, (unsigned long long)lo << 16,
                (unsigned long long)hi << 16, (unsigned long long)xf << 16);
        v->lastOsc = osc;
        v->lastOscR = pair[1];
        if (rightOut != 0)
            *rightOut = pair[1];
        return osc;
    }
}

static void arm_master(MiaEngine *e)
{
    int tgt;

    tgt = e->song->master;
    if (tgt == e->masterByte)
        return;
    e->masterFrom = e->masterCur;
    e->masterByte = tgt;
    e->masterLeft = MIA_MASTER_SLIDE_SAMPLES;
    e->masterTotal = e->masterLeft;
}

static void tick_master(MiaEngine *e)
{
    long done;
    long target;

    if (e->masterLeft <= 0)
        return;
    done = e->masterTotal - e->masterLeft;
    target = mia_audio_gain(e->masterByte);
    e->masterCur = lerp(e->masterFrom, target, done, e->masterTotal);
    e->masterLeft--;
    if (e->masterLeft <= 0)
        e->masterCur = target;
}

void mia_engine_stop(MiaEngine *e)
{
    int c;

    if (e == 0)
        return;
    for (c = 0; c < MIA_CHANNELS; c++) {
        int p;

        e->voice[c].alive = 0;
        e->voice[c].releasing = 0;
        e->voice[c].haveStep = 0;
        e->voice[c].lifeLeft = 0;
        e->voice[c].attackLeft = 0;
        for (p = 0; p < MIA_POLY - 1; p++) {
            e->poly[c][p].alive = 0;
            e->poly[c][p].releasing = 0;
            e->poly[c][p].lifeLeft = 0;
            e->poly[c][p].attackLeft = 0;
        }
    }
    e->wasRunning = 0;
    e->haveMb = 0;
}

typedef struct MiaBend {
    int pitch;
    int vol;
    int pan;
    int p4;
    int atk;
    int sus;
    int dur;
    int cut;
} MiaBend;

/* First millibeat where mia_step_of(mb) is at least step. */
static unsigned long step_start_mb(unsigned long step, int divIndex)
{
    unsigned long num;
    unsigned long den;
    unsigned long long prod;

    divIndex = clamp_div(divIndex);
    num = kDivNum[divIndex];
    den = kDivDen[divIndex];
    if (num < 1)
        num = 1;
    prod = (unsigned long long)step * 1000ULL * (unsigned long long)den;
    if ((prod % num) != 0)
        return (unsigned long)(prod / num + 1ULL);
    return (unsigned long)(prod / num);
}

unsigned long mia_mb_of_step(unsigned long step, int divIndex)
{
    return step_start_mb(step, divIndex);
}

static int swing_percent(const MiaStep *st)
{
    int p;
    int arg;

    if (cmd_slot(st, MIA_CMD_SWING, &arg) < 0)
        return 0;
    p = arg - 100;
    if (p < -100)
        p = -100;
    if (p > 100)
        p = 100;
    return p;
}

/* When this absolute step should fire. Positive swing is later. */
static unsigned long trigger_mb(const MiaChannel *ch, unsigned long step, int length)
{
    unsigned long start;
    unsigned long next;
    unsigned long span;
    int pct;
    int row;
    unsigned long mag;

    start = step_start_mb(step, ch->divIndex);
    next = step_start_mb(step + 1UL, ch->divIndex);
    if (next > start)
        span = next - start;
    else
        span = 1;
    row = (int)pat_row(ch, step, length);
    pct = swing_percent(&play_pat(ch)->step[row]);
    if (pct < 0)
        mag = (unsigned long)(-pct);
    else
        mag = (unsigned long)pct;
    mag = (span * mag) / 100UL;
    if (pct < 0) {
        if (mag >= start)
            return 0;
        return start - mag;
    }
    return start + mag;
}

static int row_swings(const MiaChannel *ch, unsigned long step, int length)
{
    int row;

    row = (int)pat_row(ch, step, length);
    return cmd_slot(&play_pat(ch)->step[row], MIA_CMD_SWING, 0) >= 0;
}

/* Swing only matters for this step and its two neighbors. */
static int swings_near(const MiaChannel *ch, unsigned long step, int length)
{
    if (row_swings(ch, step, length))
        return 1;
    if (step > 0 && row_swings(ch, step - 1UL, length))
        return 1;
    return row_swings(ch, step + 1UL, length);
}

/* 1 if some step is due, and *out is the latest one. */
static int due_step(const MiaChannel *ch, unsigned long mb, int length,
    unsigned long *out)
{
    unsigned long nominal;
    unsigned long best;
    unsigned long cand;
    int k;
    int any;

    nominal = mia_step_of(mb, ch->divIndex);
    any = 0;
    best = 0;
    for (k = -1; k <= 1; k++) {
        if (k < 0) {
            if (nominal == 0)
                continue;
            cand = nominal - 1UL;
        } else {
            cand = nominal + (unsigned long)k;
        }
        if (trigger_mb(ch, cand, length) <= mb) {
            if (!any || cand >= best) {
                best = cand;
                any = 1;
            }
        }
    }
    if (!any)
        return 0;
    *out = best;
    return 1;
}

static int samples_between(const MiaEngine *e, const MiaChannel *ch,
    unsigned long step, int length)
{
    unsigned long a;
    unsigned long b;
    unsigned long span;
    unsigned int tempo;

    a = trigger_mb(ch, step, length);
    b = trigger_mb(ch, step + 1UL, length);
    if (b > a)
        span = b - a;
    else
        span = 1;
    tempo = e->renderTempo;
    if (tempo < 2000u)
        tempo = 2000u;
    return (int)(((unsigned long long)span * 44100ULL * 6ULL) / (unsigned long long)tempo);
}

static void adopt_env(MiaVoice *v, const MiaStep *st, int atkOff, int susOff,
    int durOff, int restart)
{
    int susMs;
    int durMs;
    int atk;

    susMs = bend_gate(st->sus, susOff, MIA_SUS_MAX_MS);
    durMs = bend_gate(st->dur, durOff, MIA_DUR_MAX_MS);
    if (restart || v->releasing) {
        atk = mia_attack_samples(bend_byte(st->atk, atkOff));
        v->attackTotal = atk;
        v->attackLeft = atk;
        v->releaseLeft = 0;
        v->releasing = 0;
        if (atk <= 0)
            v->env = 32767;
        else
            v->env = 0;
    }
    if (susMs < 0) {
        v->fadeHold = 1;
        v->fadeSamples = 0;
    } else {
        v->fadeHold = 0;
        v->fadeSamples = samples_from_ms(susMs);
    }
    if (durMs < 0)
        v->lifeLeft = -1;
    else
        v->lifeLeft = samples_from_ms(durMs);
    v->alive = 1;
}

static void apply_slide(MiaEngine *e, MiaVoice *v, MiaChannel *ch, const MiaStep *st,
    int inst, const short *sample, unsigned long sampleFrames,
    int atkOff, int susOff, int durOff, int p4Off, int row, int length)
{
    int next;
    int samples;
    int fresh;
    MiaStep there;
    long noteQ8;

    next = row + 1;
    if (length < 1)
        length = 1;
    {
        int lo;
        int hi;

        if (loop_bounds(ch, length, &lo, &hi)) {
            if (next > hi)
                next = lo;
        } else if (next >= length) {
            next = 0;
        }
    }
    copy_step(&there, play_pat(ch), (unsigned long)next);
    samples = samples_between(e, ch, v->stepIndex, length);
    if (samples < 1)
        samples = 1;
    fresh = (!v->sounded || !v->alive);
    if (fresh)
        apply_row(e, v, st, inst, sample, sampleFrames,
            atkOff, susOff, durOff, p4Off, row);
    if (there.note == MIA_NOTE_REST) {
        begin_glide(v, v->curNoteQ8, 0, v->curPan, v->curP4, samples);
        v->soundRow = -1;
        v->slideArm = next;
        v->inst = inst;
        return;
    }
    if (there.note == MIA_NOTE_TIE) {
        begin_glide(v, v->curNoteQ8, there.amp, there.pan, there.p4, samples);
    } else {
        if (inst != MIA_NOISE && there.hz > 0)
            noteQ8 = mia_note_q8_from_hz((int)there.hz);
        else {
            int n;

            n = there.note;
            if (n < 1)
                n = 1;
            if (n > 127)
                n = 127;
            noteQ8 = (long)n * 256;
        }
        noteQ8 = with_tune(e->song, ch, noteQ8, (int)v->scene);
        begin_glide(v, noteQ8, there.amp, there.pan, there.p4, samples);
        adopt_env(v, &there, atkOff, susOff, durOff, fresh);
    }
    v->soundRow = next;
    v->slideArm = next;
    v->inst = inst;
    v->tail = 0;
    v->alive = 1;
}

static int chain_on(const MiaChannel *ch)
{
    return ch->chain[0].times > 0 && ch->chain[0].pat < MIA_PATTERNS;
}

static void chain_advance(MiaChannel *ch, unsigned long step)
{
    int row;
    int guard;
    int pat;
    int times;

    row = (int)ch->chainRow;
    if (row < 0 || row >= MIA_CHAIN)
        row = 0;
    pat = (int)ch->chain[row].pat;
    times = (int)ch->chain[row].times;
    if (pat < MIA_PATTERNS && times > 0 && (int)ch->playPat == pat && ch->chainLeft > 1) {
        ch->chainLeft = (unsigned char)(ch->chainLeft - 1);
        ch->patOrigin = step;
        return;
    }
    if ((int)ch->playPat == pat && times > 0)
        row++;
    for (guard = 0; guard < MIA_CHAIN; guard++) {
        if (row >= MIA_CHAIN || ch->chain[row].times == 0 || ch->chain[row].pat >= MIA_PATTERNS)
            row = 0;
        if (ch->chain[row].times > 0 && ch->chain[row].pat < MIA_PATTERNS)
            break;
        row++;
    }
    ch->chainRow = (unsigned char)row;
    ch->chainLeft = ch->chain[row].times;
    ch->playPat = ch->chain[row].pat;
    ch->patOrigin = step;
}

/* The longest playing pattern decides when a queue lands. Equal lengths
   stay with the first track, so a later playhead does not win the tie. */
static int queue_ref(const MiaSong *song)
{
    int c;
    int best;
    int bestLen;

    best = 0;
    bestLen = 0;
    for (c = 0; c < MIA_CHANNELS; c++) {
        int n;

        n = play_len(&song->ch[c]);
        if (n > bestLen) {
            bestLen = n;
            best = c;
        }
    }
    return best;
}

static unsigned long full_row(const MiaChannel *ch, unsigned long step, int length)
{
    unsigned long rel;

    if (length < 1)
        length = 1;
    if (step >= ch->patOrigin)
        rel = step - ch->patOrigin;
    else
        rel = step;
    return rel % (unsigned long)length;
}

void mia_hold_tails(MiaEngine *e, int c)
{
    int p;
    MiaVoice *v;

    if (e == 0 || c < 0 || c >= MIA_CHANNELS)
        return;
    v = &e->voice[c];
    if (v->alive) {
        v->tail = 1;
        v->soundRow = -1;
        v->slideArm = -1;
    }
    for (p = 0; p < MIA_POLY - 1; p++) {
        v = &e->poly[c][p];
        if (!v->alive)
            continue;
        v->tail = 1;
        v->soundRow = -1;
        v->slideArm = -1;
    }
}

/* Row 0 of the pattern that is already current, on this step. */
static void arm_row_restart(MiaEngine *e, unsigned long mb)
{
    int c;

    for (c = 0; c < MIA_CHANNELS; c++) {
        MiaChannel *ch;

        ch = &e->song->ch[c];
        ch->patOrigin = mia_step_of(mb, ch->divIndex);
        e->voice[c].haveStep = 0;
    }
}

static void take_scene_mix(MiaEngine *e)
{
    int s;
    int c;

    s = (int)e->song->curScene;
    if (s < 0 || s >= MIA_SCENES)
        s = 0;
    for (c = 0; c < MIA_CHANNELS; c++) {
        e->song->ch[c].mute = e->song->sceneMute[s][c] ? 1 : 0;
        e->song->ch[c].solo = e->song->sceneSolo[s][c] ? 1 : 0;
    }
    e->mixWait = 0;
    e->mixScene = s;
}

/* Queued patterns used to land on each track's own wrap, so a short
   track changed while a longer one kept triggering the old scene.
   Every waiting track now lands together. Returns 1 when the queued
   scene's mute, solo, and tempo should take over on this step. */
static int release_queues(MiaEngine *e, unsigned long mb)
{
    MiaChannel *refCh;
    MiaVoice *refV;
    unsigned long step;
    unsigned long prevRow;
    unsigned long nowRow;
    int ref;
    int length;
    int wrapped;
    int c;
    int any;
    int landed;

    e->freshQueue = 0;
    landed = 0;
    any = 0;
    for (c = 0; c < MIA_CHANNELS; c++) {
        if (e->song->ch[c].nextPat < MIA_PATTERNS)
            any = 1;
    }
    if (!any)
        return 0;
    ref = queue_ref(e->song);
    refCh = &e->song->ch[ref];
    refV = &e->voice[ref];
    step = mia_step_of(mb, refCh->divIndex);
    if (!refV->haveStep)
        return 0;
    if (step == refV->stepIndex)
        return 0;
    if (step < refV->stepIndex && refV->stepIndex - step <= 1)
        return 0;
    length = play_len(refCh);
    prevRow = full_row(refCh, refV->stepIndex, length);
    nowRow = full_row(refCh, step, length);
    wrapped = 0;
    if (length <= 1 || nowRow < prevRow)
        wrapped = 1;
    else if (step > refV->stepIndex) {
        unsigned long prevRel;
        unsigned long nowRel;

        prevRel = (refV->stepIndex >= refCh->patOrigin)
            ? refV->stepIndex - refCh->patOrigin : refV->stepIndex;
        nowRel = (step >= refCh->patOrigin) ? step - refCh->patOrigin : step;
        if (length > 0 && nowRel / (unsigned long)length > prevRel / (unsigned long)length)
            wrapped = 1;
    }
    for (c = 0; c < MIA_CHANNELS; c++) {
        MiaChannel *ch;
        int atEnd;

        ch = &e->song->ch[c];
        if (ch->nextPat >= MIA_PATTERNS)
            continue;
        atEnd = (ch->nextWhen == 0);
        if (atEnd && !wrapped)
            continue;
        if ((int)ch->playPat != (int)ch->nextPat)
            mia_hold_tails(e, c);
        ch->playPat = ch->nextPat;
        ch->editPat = ch->playPat;
        ch->nextPat = MIA_PAT_NONE;
        ch->nextWhen = 0;
        e->freshQueue = 1;
        if (atEnd) {
            ch->patOrigin = mia_step_of(mb, ch->divIndex);
            e->voice[c].haveStep = 0;
        }
    }
    if (e->mixWait && (e->mixWhen || wrapped)) {
        take_scene_mix(e);
        landed = 1;
        /* The scene's own patterns start together at the first step.
           A pattern change that is not a scene keeps the row it landed on
           when it was queued for the next step. */
        arm_row_restart(e, mb);
    }
    return landed;
}

/* A rewind back to the top restarts the pattern that is already playing.
   A chain takes the next line when nothing is queued. The shared gate
   owns nextPat, so a wrap here does not change pattern on its own. */
static void take_queue(MiaEngine *e, MiaChannel *ch, const MiaVoice *v, unsigned long step)
{
    int length;
    long long diff;
    unsigned long prev;
    unsigned long now;

    if (e->freshQueue)
        return;
    if (!v->haveStep)
        return;
    diff = (long long)step - (long long)v->stepIndex;
    if (diff < -1) {
        ch->patOrigin = step;
        return;
    }
    /* A marked loop repeats those rows and does not advance the queue. */
    if (ch->loopOn && (int)ch->playPat == (int)ch->loopPat)
        return;
    length = play_len(ch);
    prev = pat_row(ch, v->stepIndex, length);
    now = pat_row(ch, step, length);
    if (now >= prev)
        return;
    if (ch->nextPat < MIA_PATTERNS)
        return;
    if (chain_on(ch)) {
        int prevPat;
        int idx;

        prevPat = (int)ch->playPat;
        chain_advance(ch, step);
        if ((int)ch->playPat != prevPat) {
            idx = (int)(ch - e->song->ch);
            mia_hold_tails(e, idx);
            ch->editPat = ch->playPat;
        }
    }
}

static void park_into(MiaVoice *slot, const MiaVoice *lead)
{
    int home;

    home = slot->home;
    *slot = *lead;
    slot->home = home;
    slot->haveStep = 0;
}

/* A note that is fading is still sounding. An idle slot is the only
   one a new chord may take without cutting that sustain. */
static MiaVoice *spare_slot(MiaEngine *e, int c, int n)
{
    MiaVoice *oldestFade;
    MiaVoice *oldest;
    MiaVoice *oldestTail;
    unsigned long fadeBorn;
    unsigned long born;
    unsigned long tailBorn;
    int i;

    oldestFade = 0;
    oldest = 0;
    oldestTail = 0;
    fadeBorn = ~0UL;
    born = ~0UL;
    tailBorn = ~0UL;
    for (i = 0; i < n; i++) {
        MiaVoice *slot;

        slot = &e->poly[c][i];
        if (!slot->alive)
            return slot;
        /* A note from the previous pattern finishes. Steal it last. */
        if (slot->tail) {
            if (oldestTail == 0 || slot->born < tailBorn) {
                oldestTail = slot;
                tailBorn = slot->born;
            }
            continue;
        }
        if (slot->releasing && (oldestFade == 0 || slot->born < fadeBorn)) {
            oldestFade = slot;
            fadeBorn = slot->born;
        }
        if (oldest == 0 || slot->born < born) {
            oldest = slot;
            born = slot->born;
        }
    }
    if (oldestFade != 0)
        return oldestFade;
    if (oldest != 0)
        return oldest;
    return oldestTail;
}

static void park_lead(MiaEngine *e, int c)
{
    MiaVoice *lead;
    MiaVoice *slot;
    int limit;
    int n;
    int other;
    int open;

    lead = &e->voice[c];
    if (!lead->alive)
        return;
    /* A note that still belongs to the previous scene steps aside too,
       even on a monophonic instrument, and keeps that scene's sound. */
    other = (int)lead->scene != playing_scene(e);
    limit = tone_voices(e->song, &e->song->ch[c], playing_scene(e));
    if (lead->tail || other) {
        n = MIA_POLY - 1;
    } else {
        if (limit < 2)
            return;
        n = limit - 1;
        if (n > MIA_POLY - 1)
            n = MIA_POLY - 1;
    }
    if (n < 1)
        return;
    slot = spare_slot(e, c, n);
    if (slot == 0)
        return;
    open = other && !lead->tail && lead->lifeLeft < 0 && !lead->releasing;
    park_into(slot, lead);
    if (!other)
        return;
    slot->tail = 1;
    slot->soundRow = -1;
    slot->slideArm = -1;
    /* An open sustain has no duration left to count. The scene change
       lets it finish through the release it already had armed. */
    if (open) {
        slot->fadeHold = 0;
        if (slot->fadeSamples <= 0)
            slot->fadeSamples = MIA_RELEASE_SAMPLES;
        begin_release(slot, slot->fadeSamples);
    }
    lead->alive = 0;
}

static MiaVoice *open_poly(MiaEngine *e, int c, int limit)
{
    int n;

    n = limit - 1;
    if (n > MIA_POLY - 1)
        n = MIA_POLY - 1;
    if (n < 1)
        return 0;
    return spare_slot(e, c, n);
}

static void play_row(MiaEngine *e, int c, const MiaStep *st, int inst,
    const short *sample, unsigned long sampleFrames, const MiaBend *bend, int row)
{
    int i;
    int limit;

    if (st->note == MIA_NOTE_REST || st->note == MIA_NOTE_TIE) {
        if (!e->voice[c].tail)
            apply_row(e, &e->voice[c], st, inst, sample, sampleFrames,
                bend->atk, bend->sus, bend->dur, bend->p4, row);
        for (i = 0; i < MIA_POLY - 1; i++) {
            if (!e->poly[c][i].alive || e->poly[c][i].tail)
                continue;
            apply_row(e, &e->poly[c][i], st, inst, sample, sampleFrames,
                bend->atk, bend->sus, bend->dur, bend->p4, row);
        }
        return;
    }
    park_lead(e, c);
    apply_row(e, &e->voice[c], st, inst, sample, sampleFrames,
        bend->atk, bend->sus, bend->dur, bend->p4, row);
    limit = tone_voices(e->song, &e->song->ch[c], playing_scene(e));
    for (i = 0; i < 2; i++) {
        MiaStep one;
        MiaVoice *slot;
        unsigned char n;

        n = st->chord[i];
        if (n == 0 || n == MIA_NOTE_TIE)
            continue;
        slot = open_poly(e, c, limit);
        if (slot == 0)
            return;
        one = *st;
        one.note = n;
        one.hz = 0;
        one.chord[0] = 0;
        one.chord[1] = 0;
        apply_row(e, slot, &one, inst, sample, sampleFrames,
            bend->atk, bend->sus, bend->dur, bend->p4, row);
    }
}

/* Solo blocks new notes on the other tracks. A note that is already
   sounding keeps going, the same way mute does. */
static int solo_blocks(const MiaEngine *e, int c)
{
    int s;
    int any;

    any = 0;
    if (e == 0 || e->song == 0)
        return 0;
    for (s = 0; s < MIA_CHANNELS; s++) {
        if (e->song->ch[s].solo) {
            any = 1;
            break;
        }
    }
    if (!any)
        return 0;
    return e->song->ch[c].solo ? 0 : 1;
}

static void consider_step(MiaEngine *e, int c, unsigned long mb,
    const short *sample, unsigned long sampleFrames, const MiaBend *bend,
    int *bpmOut)
{
    MiaVoice *v;
    MiaChannel *ch;
    int length;
    unsigned long step;
    long long diff;
    unsigned long row;
    MiaStep st;
    int arg;

    v = &e->voice[c];
    ch = &e->song->ch[c];
    length = play_len(ch);
    /* No swing nearby: the step is the grid step. One divide, same as before. */
    step = mia_step_of(mb, ch->divIndex);
    if (swings_near(ch, step, length)) {
        if (!due_step(ch, mb, length, &step))
            return;
    }
    if (!v->haveStep) {
        diff = 1;
    } else if (step == v->stepIndex) {
        return;
    } else {
        diff = (long long)step - (long long)v->stepIndex;
        /* A one-step backward jitter is the clock correcting itself.
           A real rewind (back to beat 1) jumps further and retriggers. */
        if (diff < 0 && diff >= -1)
            return;
    }
    take_queue(e, ch, v, step);
    length = play_len(ch);
    v->haveStep = 1;
    v->stepIndex = step;
    row = pat_row(ch, step, length);
    copy_step(&st, play_pat(ch), row);
    /* A BPM command is the clock, not the note. Mute and probability still let it through.
       The caller keeps the first value, so track 1 wins a tie on this millibeat. */
    if (bpmOut != 0 && *bpmOut < 0 && cmd_slot(&st, MIA_CMD_BPM, &arg) >= 0) {
        if (arg >= 20 && arg <= 255)
            *bpmOut = arg;
    }
    if (ch->mute)
        return;
    if (solo_blocks(e, c))
        return;
    e->triggers[c] += 1;
    if (cmd_slot(&st, MIA_CMD_PROB, &arg) >= 0) {
        unsigned int roll;

        if (arg <= 0)
            return;
        if (arg < 100) {
            e->roll = e->roll * 1664525UL + 1013904223UL;
            roll = (e->roll >> 16) % 100U;
            if (roll >= (unsigned int)arg)
                return;
        }
    }
    {
        const MiaKit *kit;
        int inst;
        const short *smp;
        unsigned long nframes;

        kit = active_kit(e->song, ch, playing_scene(e));
        inst = kit ? (int)kit->instrument : (int)ch->instrument;
        smp = sample;
        nframes = sampleFrames;
        if (kit != 0 && kit->sample != 0 && kit->instrument == MIA_WAV) {
            smp = kit->sample;
            nframes = kit->sampleFrames;
        }
        if (cmd_slot(&st, MIA_CMD_SLIDE, 0) >= 0) {
            if (v->tail || (v->alive && (int)v->scene != playing_scene(e)))
                park_lead(e, c);
            apply_slide(e, v, ch, &st, inst, smp, nframes,
                bend->atk, bend->sus, bend->dur, bend->p4, (int)row, length);
            return;
        }
        if (v->slideArm == (int)row) {
            v->slideArm = -1;
            return;
        }
        play_row(e, c, &st, inst, smp, nframes, bend, (int)row);
    }
}

static void bend_clear(MiaBend *b)
{
    b->pitch = 0;
    b->vol = 0;
    b->pan = 0;
    b->p4 = 0;
    b->atk = 0;
    b->sus = 0;
    b->dur = 0;
    b->cut = 0;
}

void mia_preview(MiaEngine *e, int channel, unsigned char note)
{
    MiaStep st;
    MiaBend bend;
    const MiaChannel *ch;
    const MiaKit *kit;
    const short *smp;
    unsigned long nframes;
    int inst;

    if (e == 0 || e->song == 0)
        return;
    if (channel < 0 || channel >= MIA_CHANNELS)
        return;
    if (note < 1 || note > 127)
        return;
    ch = &e->song->ch[channel];
    memset(&st, 0, sizeof st);
    st.note = note;
    st.amp = 128;
    st.pan = 128;
    st.dur = 500;
    st.sus = 120;
    bend_clear(&bend);
    kit = active_kit(e->song, ch, clamp_scene((int)e->song->curScene));
    inst = kit ? (int)kit->instrument : (int)ch->instrument;
    smp = ch->sample;
    nframes = ch->sampleFrames;
    if (kit != 0 && kit->instrument == MIA_WAV && kit->sample != 0) {
        smp = kit->sample;
        nframes = kit->sampleFrames;
    }
    /* Row -1 means this voice is a preview. The screen row must not
       pull the pitch back onto the pattern. */
    play_row(e, channel, &st, inst, smp, nframes, &bend, -1);
}

void mia_preview_wav(MiaEngine *e, int channel, const short *pcm,
    unsigned long frames, int chans)
{
    MiaStep st;
    MiaBend bend;

    if (e == 0 || pcm == 0 || frames == 0)
        return;
    if (channel < 0 || channel >= MIA_CHANNELS)
        return;
    e->hear = pcm;
    e->hearFrames = frames;
    e->hearChans = (unsigned char)sample_span(chans);
    e->hearCh = channel;
    memset(&st, 0, sizeof st);
    st.note = 60;
    if (e->song != 0) {
        int root;

        root = (int)e->song->kit[clamp_scene((int)e->song->curScene)][channel].wavRoot;
        if (root >= 1 && root <= 127)
            st.note = (unsigned char)root;
    }
    st.amp = 180;
    st.pan = 128;
    st.dur = 1500;
    st.sus = 800;
    bend_clear(&bend);
    play_row(e, channel, &st, MIA_WAV, pcm, frames, &bend, 0);
}

static void bend_add(MiaBend *b, int dest, int offset)
{
    if (offset == 0)
        return;
    if (dest == MIA_DEST_VOL)
        b->vol += offset;
    else if (dest == MIA_DEST_PAN)
        b->pan += offset;
    else if (dest == MIA_DEST_P4)
        b->p4 += offset;
    else if (dest == MIA_DEST_ATK)
        b->atk += offset;
    else if (dest == MIA_DEST_SUS)
        b->sus += offset;
    else if (dest == MIA_DEST_DUR)
        b->dur += offset;
    else if (dest == MIA_DEST_CUT)
        b->cut += offset;
    else
        b->pitch += offset;
}

static int shape_step(int off)
{
    int d;

    d = off / 85;
    if (d < -3)
        d = -3;
    if (d > 3)
        d = 3;
    return d;
}

static int shaped(int base, int delta)
{
    int s;

    s = base + delta;
    if (s < 0)
        s = 0;
    if (s > MIA_LFO_ISAW)
        s = MIA_LFO_ISAW;
    return s;
}

static unsigned int scale_inc(unsigned int inc, int rateMod)
{
    int s;

    s = 256 + rateMod;
    if (s < 32)
        s = 32;
    if (s > 1024)
        s = 1024;
    return (unsigned int)(((unsigned long long)inc * (unsigned int)s) >> 8);
}

/* Samples in one bar-mode cycle, as a 32-bit phase step. */
static unsigned int bar_sample_inc(unsigned short barsQ, unsigned int meter,
    unsigned int tempo)
{
    unsigned long cycleMb;
    unsigned long bpm;
    unsigned long long samples;

    if (barsQ < 1)
        barsQ = 1;
    if (barsQ > 1024)
        barsQ = 1024;
    if (meter < 1)
        meter = 4;
    bpm = tempo / 100u;
    if (bpm < 1)
        bpm = 1;
    cycleMb = (unsigned long)barsQ * (unsigned long)meter * 1000UL / 64UL;
    if (cycleMb < 1)
        cycleMb = 1;
    samples = (unsigned long long)cycleMb * 2646ULL / (unsigned long long)bpm;
    if (samples < 1)
        samples = 1;
    return (unsigned int)((1ULL << 32) / samples);
}

/* A scene's modulator stays open while one of its notes is still held.
   A tail from the previous scene does not follow the new scene's envelope. */
static int scene_held(const MiaEngine *e, int scene, int ch)
{
    int p;

    if (ch < 0 || ch >= MIA_CHANNELS)
        return 0;
    if (e->voice[ch].alive && !e->voice[ch].releasing
            && (int)e->voice[ch].scene == scene)
        return 1;
    for (p = 0; p < MIA_POLY - 1; p++) {
        const MiaVoice *slot;

        slot = &e->poly[ch][p];
        if (slot->alive && !slot->releasing && (int)slot->scene == scene)
            return 1;
    }
    return 0;
}

static void env_begin_release(MiaEngine *e, int scene, int i, const MiaEnv *env)
{
    int rel;

    scene = clamp_scene(scene);
    if (env->relMs == 0) {
        e->envLevel[scene][i] = 0;
        e->envStage[scene][i] = 0;
        e->envLeft[scene][i] = 0;
        e->envTotal[scene][i] = 0;
        return;
    }
    rel = samples_from_ms((int)env->relMs);
    if (rel < 1)
        rel = 1;
    e->envFrom[scene][i] = e->envLevel[scene][i];
    e->envStage[scene][i] = 4;
    e->envLeft[scene][i] = rel;
    e->envTotal[scene][i] = rel;
}

static void env_begin_decay(MiaEngine *e, int scene, int i, const MiaEnv *env)
{
    int dec;

    scene = clamp_scene(scene);
    if (env->decMs == 0) {
        e->envStage[scene][i] = 3;
        e->envLevel[scene][i] = (int)env->susLvl;
        e->envLeft[scene][i] = 0;
        e->envTotal[scene][i] = 0;
        return;
    }
    dec = samples_from_ms((int)env->decMs);
    if (dec < 1)
        dec = 1;
    e->envStage[scene][i] = 2;
    e->envLevel[scene][i] = 255;
    e->envLeft[scene][i] = dec;
    e->envTotal[scene][i] = dec;
}

static void env_note_on(MiaEngine *e, int scene, int channel)
{
    int i;

    if (channel < 0 || channel >= MIA_CHANNELS)
        return;
    scene = clamp_scene(scene);
    for (i = 0; i < MIA_PLAY_ENVS; i++) {
        MiaEnv *env;
        int atk;
        int home;

        home = i / MIA_KIT_ENVS;
        env = play_env(e->song, scene, i);
        if (home != channel || env->depth == 0)
            continue;
        if (env->atkMs == 0) {
            env_begin_decay(e, scene, i, env);
            continue;
        }
        atk = samples_from_ms(env->atkMs);
        e->envStage[scene][i] = 1;
        e->envLevel[scene][i] = 0;
        e->envFrom[scene][i] = 0;
        e->envLeft[scene][i] = atk;
        e->envTotal[scene][i] = atk;
    }
}

static void tick_envelopes(MiaEngine *e, int scene, MiaBend *bend)
{
    int i;

    scene = clamp_scene(scene);
    for (i = 0; i < MIA_PLAY_ENVS; i++) {
        MiaEnv *env;
        int ch;
        int off;
        int held;

        ch = i / MIA_KIT_ENVS;
        env = play_env(e->song, scene, i);
        if (ch < 0 || ch >= MIA_CHANNELS)
            continue;
        held = scene_held(e, scene, ch);
        if (e->envStage[scene][i] == 1) {
            if (!held) {
                env_begin_release(e, scene, i, env);
            } else {
                if (e->envLeft[scene][i] > 0)
                    e->envLeft[scene][i]--;
                if (e->envTotal[scene][i] > 0)
                    e->envLevel[scene][i] = (int)((255L * (e->envTotal[scene][i] - e->envLeft[scene][i])) / e->envTotal[scene][i]);
                if (e->envLeft[scene][i] <= 0)
                    env_begin_decay(e, scene, i, env);
            }
        } else if (e->envStage[scene][i] == 2) {
            if (!held) {
                env_begin_release(e, scene, i, env);
            } else {
                if (e->envLeft[scene][i] > 0)
                    e->envLeft[scene][i]--;
                if (e->envTotal[scene][i] > 0) {
                    int done;

                    done = (int)(e->envTotal[scene][i] - e->envLeft[scene][i]);
                    e->envLevel[scene][i] = 255 + (int)(((long)((int)env->susLvl - 255) * done) / e->envTotal[scene][i]);
                }
                if (e->envLeft[scene][i] <= 0) {
                    e->envStage[scene][i] = 3;
                    e->envLevel[scene][i] = (int)env->susLvl;
                }
            }
        } else if (e->envStage[scene][i] == 3) {
            e->envLevel[scene][i] = (int)env->susLvl;
            if (!held)
                env_begin_release(e, scene, i, env);
        } else if (e->envStage[scene][i] == 4) {
            if (e->envLeft[scene][i] > 0)
                e->envLeft[scene][i]--;
            if (e->envTotal[scene][i] > 0 && e->envLeft[scene][i] > 0)
                e->envLevel[scene][i] = (int)(((long)e->envFrom[scene][i] * e->envLeft[scene][i]) / e->envTotal[scene][i]);
            else {
                e->envLevel[scene][i] = 0;
                e->envStage[scene][i] = 0;
            }
        }
        if (env->depth == 0 || e->envLevel[scene][i] <= 0)
            continue;
        if (env->dest == MIA_DEST_LFO || env->dest == MIA_DEST_LFO_RATE)
            continue;
        if (env->dest >= MIA_DEST_COUNT)
            continue;
        off = (e->envLevel[scene][i] * (int)env->depth) / 255;
        if (off != 0)
            bend_add(&bend[ch], (int)env->dest, off);
    }
}

/* One pole. The coefficient is hz / (hz + sr/2pi), so it stays stable. */
static unsigned int pole_q16(int hz)
{
    if (hz < 20)
        hz = 20;
    if (hz > 20000)
        hz = 20000;
    return (unsigned int)(((unsigned long long)hz << 16) / (unsigned long long)(hz + 7019));
}

static long apply_filter(MiaVoice *v, long x, int extraHz, int ear)
{
    int mode;
    int hz;
    unsigned int a;
    long y;
    long *mem;

    mem = ear ? &v->filtYR : &v->filtY;
    mode = v->curFilt;
    if (mode != 1 && mode != 2) {
        *mem = x;
        return x;
    }
    hz = v->curCut + extraHz;
    /* 0 closes a low pass and opens a high pass. The top of the range
       does the opposite, so the filter can get out of the way. */
    if (hz <= 0) {
        *mem = 0;
        return (mode == 1) ? 0 : x;
    }
    if (hz >= 20000) {
        *mem = x;
        return (mode == 1) ? x : 0;
    }
    a = pole_q16(hz);
    y = *mem + (long)(((long long)(x - *mem) * (long long)a) >> 16);
    *mem = y;
    if (mode == 2)
        return x - y;
    return y;
}

static void apply_render_tempo(MiaEngine *e, unsigned int t, unsigned int *tempo,
    unsigned int *quot, unsigned int *rem)
{
    unsigned long long num;

    if (t < 2000u)
        t = 2000u;
    if (t > 40000u)
        t = 40000u;
    e->song->tempo = (unsigned short)t;
    e->renderTempo = t;
    *tempo = t;
    num = (unsigned long long)t << 16;
    *quot = (unsigned int)(num / 264600ULL);
    *rem = (unsigned int)(num % 264600ULL);
}

static void latch_tempo(MiaEngine *e, int bpm, unsigned int *tempo,
    unsigned int *quot, unsigned int *rem)
{
    if (e->tempoLock)
        return;
    if (bpm < 20)
        bpm = 20;
    if (bpm > 255)
        bpm = 255;
    apply_render_tempo(e, (unsigned int)bpm * 100u, tempo, quot, rem);
}

/* The BPM stored on the scene that just became current. A later BPM
   command in this same step can still replace it for the live clock. */
static void latch_scene_tempo(MiaEngine *e, unsigned int *tempo,
    unsigned int *quot, unsigned int *rem)
{
    int s;

    if (e->tempoLock || e->song == 0)
        return;
    s = clamp_scene((int)e->song->curScene);
    apply_render_tempo(e, e->song->sceneTempo[s], tempo, quot, rem);
    e->song->sceneTempo[s] = e->song->tempo;
}

static long sat_sample(long x)
{
    if (x > 32767)
        return 32767;
    if (x < -32767)
        return -32767;
    return x;
}

/* Read a fractional delay. delayQ8 is samples in 8.8 fixed point. */
static long cho_tap(const short *buf, unsigned int pos, int delayQ8)
{
    int di;
    int frac;
    int i;
    int j;
    long a;
    long b;

    if (delayQ8 < 256)
        delayQ8 = 256;
    if (delayQ8 > (MIA_CHO_LEN - 2) * 256)
        delayQ8 = (MIA_CHO_LEN - 2) * 256;
    di = delayQ8 >> 8;
    frac = delayQ8 & 255;
    i = ((int)pos - di) & (MIA_CHO_LEN - 1);
    j = (i + 1) & (MIA_CHO_LEN - 1);
    a = buf[i];
    b = buf[j];
    return a + ((b - a) * frac >> 8);
}

/* Six chorus taps, three for each ear. One slow sine moves all of them.
   Width 0 sums the ears. Width 255 keeps them apart. */
static void chorus_stereo(MiaEngine *e, int scene, int c, long inL, long inR,
    int delay, int depth, int speed, int mix, int fb, int width,
    long *outL, long *outR)
{
    static const int ratio[6] = {184, 256, 332, 214, 288, 358};
    int t;
    int base;
    int mhz;
    unsigned int inc;
    long sumL;
    long sumR;
    long mid;
    long side;
    long wetL;
    long wetR;
    int fbG;
    int dryG;

    if (c < 0 || c >= MIA_CHANNELS)
        c = 0;
    scene = clamp_scene(scene);
    if (delay < 0)
        delay = 0;
    if (delay > 255)
        delay = 255;
    if (depth < 0)
        depth = 0;
    if (depth > 255)
        depth = 255;
    if (speed < 0)
        speed = 0;
    if (speed > 255)
        speed = 255;
    if (mix < 0)
        mix = 0;
    if (mix > 255)
        mix = 255;
    if (fb < 0)
        fb = 0;
    if (fb > 255)
        fb = 255;
    if (width < 0)
        width = 0;
    if (width > 255)
        width = 255;
    mhz = (speed * 7000) / 255;
    inc = 0;
    if (mhz > 0)
        inc = (unsigned int)(((unsigned long long)mhz << 32) / 44100000ULL);
    base = 140 + (delay * 1100) / 255;
    sumL = 0;
    sumR = 0;
    for (t = 0; t < 6; t++) {
        int center;
        int excursion;
        long lfo;
        int delayQ8;
        long tap;

        e->choPhase[scene][c][t] += inc;
        lfo = sine_at(e->choPhase[scene][c][t]);
        center = (base * ratio[t]) >> 8;
        excursion = (depth * center) / 512;
        delayQ8 = (center << 8) + (int)((lfo * excursion) >> 7);
        tap = cho_tap(t < 3 ? e->choL[scene][c] : e->choR[scene][c], e->choPos[scene][c], delayQ8);
        if (t < 3)
            sumL += tap;
        else
            sumR += tap;
    }
    sumL /= 3;
    sumR /= 3;
    mid = (sumL + sumR) / 2;
    side = (sumL - sumR) / 2;
    wetL = mid + (side * width) / 255;
    wetR = mid - (side * width) / 255;
    dryG = 255 - mix;
    *outL = (inL * dryG + wetL * mix) / 255;
    *outR = (inR * dryG + wetR * mix) / 255;
    fbG = (fb * 220) / 255;
    e->choL[scene][c][e->choPos[scene][c]] = (short)sat_sample(inL + (sumL * fbG) / 256);
    e->choR[scene][c][e->choPos[scene][c]] = (short)sat_sample(inR + (sumR * fbG) / 256);
    e->choPos[scene][c] = (e->choPos[scene][c] + 1u) & (unsigned int)(MIA_CHO_LEN - 1);
}

/* One echo, then feedback. A left signal is written onto the right
   line, so the first repeat comes back on the opposite side and
   further repeats ping-pong around that spot. */
static void delay_pingpong(MiaEngine *e, int scene, int c, long inL, long inR,
    int ms, int fb, int mix, long *outL, long *outR)
{
    int delay;
    int fbG;
    int dryG;
    unsigned int pos;
    unsigned int at;
    long echoL;
    long echoR;

    if (c < 0 || c >= MIA_CHANNELS)
        c = 0;
    scene = clamp_scene(scene);
    if (ms < 2)
        ms = 2;
    if (ms > 1000)
        ms = 1000;
    if (fb < 0)
        fb = 0;
    if (fb > 255)
        fb = 255;
    if (mix < 0)
        mix = 0;
    if (mix > 255)
        mix = 255;
    delay = (ms * MIA_RATE) / 1000;
    if (delay < 1)
        delay = 1;
    if (delay > MIA_DLY_LEN - 1)
        delay = MIA_DLY_LEN - 1;
    pos = e->dlyPos[scene][c];
    at = (pos - (unsigned int)delay) & (unsigned int)(MIA_DLY_LEN - 1);
    echoL = e->dlyL[scene][c][at];
    echoR = e->dlyR[scene][c][at];
    dryG = 255 - mix;
    *outL = (inL * dryG + echoL * mix) / 255;
    *outR = (inR * dryG + echoR * mix) / 255;
    fbG = (fb * 240) / 255;
    e->dlyL[scene][c][pos] = (short)sat_sample(inR + (echoR * fbG) / 256);
    e->dlyR[scene][c][pos] = (short)sat_sample(inL + (echoL * fbG) / 256);
    e->dlyPos[scene][c] = (pos + 1u) & (unsigned int)(MIA_DLY_LEN - 1);
}

/* Center leaves a stereo sample's image alone. Hard left keeps the left
   ear and silences the right. Hard right does the opposite. */
static void balance_stereo(int pan, long inL, long inR, long *outL, long *outR)
{
    int balL;
    int balR;

    if (pan < 0)
        pan = 0;
    if (pan > 255)
        pan = 255;
    if (pan <= 128) {
        balL = 256;
        balR = pan * 2;
    } else {
        balL = (255 - pan) * 2;
        balR = 256;
    }
    *outL = mul_shr(inL, balL, 8);
    *outR = mul_shr(inR, balR, 8);
}

void mia_render(MiaEngine *e, short *interleaved, int frames,
    MiaClockPos *pos, unsigned int tempo, unsigned int meter, int running)
{
    const short *snap[MIA_SCENES][MIA_CHANNELS];
    unsigned long snapN[MIA_SCENES][MIA_CHANNELS];
    unsigned char snapCh[MIA_SCENES][MIA_CHANNELS];
    unsigned int quot;
    unsigned int rem;
    unsigned int lfoInc[MIA_SCENES][MIA_PLAY_LFOS];
    unsigned int tempoIn;
    int i;
    int c;
    int n;

    if (e == 0 || e->song == 0 || interleaved == 0 || frames < 1 || pos == 0)
        return;
    /*
     * Take the sample pointers once. The app sets the pointer to null
     * before it frees the old buffer, and this callback runs to the end
     * before that free continues, so the snapshot stays valid.
     */
        for (n = 0; n < MIA_SCENES; n++) {
        for (c = 0; c < MIA_CHANNELS; c++) {
            const MiaKit *kit;

            snap[n][c] = e->song->ch[c].sample;
            snapN[n][c] = e->song->ch[c].sampleFrames;
            snapCh[n][c] = e->song->ch[c].sampleCh;
            kit = active_kit(e->song, &e->song->ch[c], n);
            if (kit != 0 && kit->instrument == MIA_WAV && kit->sample != 0) {
                snap[n][c] = kit->sample;
                snapN[n][c] = kit->sampleFrames;
                snapCh[n][c] = kit->sampleCh;
            }
            if (e->hear != 0 && c == e->hearCh && e->hearFrames > 0) {
                snap[n][c] = e->hear;
                snapN[n][c] = e->hearFrames;
                snapCh[n][c] = e->hearChans;
            }
            if (snap[n][c] == 0) {
                snapN[n][c] = 0;
                snapCh[n][c] = 1;
            }
        }
        }
    if (tempo < 2000u)
        tempo = 2000u;
    if (tempo > 40000u)
        tempo = 40000u;
    tempoIn = tempo;
    e->tempoLatch = 0;
    e->renderTempo = tempo;
    if (meter < 1)
        meter = 4;
    if (meter > 32)
        meter = 32;
    for (i = 0; i < MIA_SCENES; i++) {
        for (n = 0; n < MIA_PLAY_LFOS; n++) {
            MiaLfo *lfo;

            lfo = play_lfo(e->song, i, n);
            if (lfo->mode == MIA_LFO_MS)
                lfoInc[i][n] = mia_lfo_ms_inc(lfo->ms);
            else
                lfoInc[i][n] = 0;
        }
    }
    {
        unsigned long long num;

        num = (unsigned long long)tempo << 16;
        quot = (unsigned int)(num / 264600ULL);
        rem = (unsigned int)(num % 264600ULL);
    }
    arm_master(e);
    /* Stopping the clock does not cut a note. Its duration and sustain
       keep counting. A new step is not considered while the clock is stopped. */
    if (running)
        e->wasRunning = 1;
    else
        e->wasRunning = 0;

    for (i = 0; i < frames; i++) {
        unsigned long mb;
        long accL;
        long accR;
        long outL;
        long outR;
        MiaBend bend[MIA_SCENES][MIA_CHANNELS];
        int scene;
        int wave[MIA_PLAY_LFOS];
        int depthMod[MIA_PLAY_LFOS];
        int rateMod[MIA_PLAY_LFOS];
        int shapeMod[MIA_PLAY_LFOS];
        int hot[MIA_GROUPS];
        int bpmPick;
        int g;

        mb = (unsigned long)(pos->mb_q16 >> 16);
        for (scene = 0; scene < MIA_SCENES; scene++) {
        for (c = 0; c < MIA_CHANNELS; c++)
            bend_clear(&bend[scene][c]);
        for (n = 0; n < MIA_PLAY_LFOS; n++) {
            MiaLfo *lfo;
            unsigned int phase;
            unsigned int inc;

            lfo = play_lfo(e->song, scene, n);
            if (lfo->mode == MIA_LFO_MS) {
                inc = lfoInc[scene][n];
                if (e->lfoRate[scene][n] != 0)
                    inc = scale_inc(inc, e->lfoRate[scene][n]);
                e->lfoPhase[scene][n] += inc;
                phase = e->lfoPhase[scene][n] - inc;
            } else {
                phase = mia_lfo_phase_bar(lfo->barsQ, meter, mb);
                if (e->lfoRate[scene][n] != 0) {
                    int delta;

                    delta = (int)scale_inc(bar_sample_inc(lfo->barsQ, meter, tempo),
                        e->lfoRate[scene][n]);
                    delta -= (int)bar_sample_inc(lfo->barsQ, meter, tempo);
                    e->lfoPhase[scene][n] += (unsigned int)delta;
                    phase += e->lfoPhase[scene][n];
                }
            }
            wave[n] = mia_lfo_wave(shaped(lfo->shape, e->lfoShape[scene][n]), phase);
            depthMod[n] = 0;
            rateMod[n] = 0;
            shapeMod[n] = 0;
        }
        for (n = 0; n < MIA_PLAY_LFOS; n++) {
            MiaLfo *lfo;
            int track;
            int target;
            int off;
            int home;
            int local;

            lfo = play_lfo(e->song, scene, n);
            home = n / MIA_KIT_LFOS;
            local = n % MIA_KIT_LFOS;
            track = lfo->track;
            if (track < MIA_CHANNELS || track >= MIA_CHANNELS + MIA_KIT_LFOS)
                continue;
            target = track - MIA_CHANNELS;
            if (target == local || target < 0 || target >= MIA_KIT_LFOS)
                continue;
            target = home * MIA_KIT_LFOS + target;
            off = mia_lfo_offset(wave[n], e->lfoAmt[scene][n]);
            if (off == 0)
                continue;
            if (lfo->dest == 1)
                rateMod[target] += off;
            else if (lfo->dest == 2)
                shapeMod[target] += shape_step(off);
            else
                depthMod[target] += off;
        }
        for (n = 0; n < MIA_PLAY_LFOS; n++) {
            MiaLfo *lfo;
            int track;
            int dest;
            int eff;
            int offset;
            int home;
            int ei;

            lfo = play_lfo(e->song, scene, n);
            home = n / MIA_KIT_LFOS;
            eff = (int)lfo->depth + depthMod[n];
            for (ei = 0; ei < MIA_KIT_ENVS; ei++) {
                MiaEnv *env;
                int eid;
                int which;
                int off;

                eid = home * MIA_KIT_ENVS + ei;
                env = &e->song->kit[scene][home].env[ei];
                if ((env->dest != MIA_DEST_LFO && env->dest != MIA_DEST_LFO_RATE)
                        || env->depth == 0 || e->envLevel[scene][eid] <= 0)
                    continue;
                which = (int)e->song->kit[scene][home].envLfo[ei];
                if (which < 0 || which >= MIA_KIT_LFOS)
                    continue;
                if (home * MIA_KIT_LFOS + which != n)
                    continue;
                off = (e->envLevel[scene][eid] * (int)env->depth) / 255;
                if (env->dest == MIA_DEST_LFO_RATE)
                    rateMod[n] += off;
                else
                    eff += off;
            }
            if (eff < 0)
                eff = 0;
            if (eff > 255)
                eff = 255;
            e->lfoAmt[scene][n] = eff;
            e->lfoRate[scene][n] = rateMod[n];
            if (shapeMod[n] < -3)
                shapeMod[n] = -3;
            if (shapeMod[n] > 3)
                shapeMod[n] = 3;
            e->lfoShape[scene][n] = shapeMod[n];
            track = lfo->track;
            if (track < 0 || track >= MIA_CHANNELS || eff == 0)
                continue;
            dest = lfo->dest;
            if (dest < 0 || dest >= MIA_DEST_COUNT)
                dest = MIA_DEST_PITCH;
            offset = mia_lfo_offset(wave[n], eff);
            bend_add(&bend[scene][track], dest, offset);
        }
        }
        if (!running) {
            e->haveMb = 0;
        } else if (!e->haveMb || mb != e->lastMb) {
            /* The grid only moves when the millibeat changes, which is
               many samples apart. Checking every sample pegs a G3. */
            e->haveMb = 1;
            e->lastMb = mb;
            bpmPick = -1;
            if (release_queues(e, mb))
                latch_scene_tempo(e, &tempo, &quot, &rem);
            if (e->restartRows) {
                arm_row_restart(e, mb);
                e->restartRows = 0;
            }
            scene = playing_scene(e);
            for (c = 0; c < MIA_CHANNELS; c++)
                consider_step(e, c, mb, snap[scene][c], snapN[scene][c],
                    &bend[scene][c], &bpmPick);
            if (bpmPick >= 0)
                latch_tempo(e, bpmPick, &tempo, &quot, &rem);
        }
        for (scene = 0; scene < MIA_SCENES; scene++)
            tick_envelopes(e, scene, bend[scene]);
        tick_master(e);
        for (g = 0; g < MIA_GROUPS; g++)
            hot[g] = 0;
        for (c = 0; c < MIA_CHANNELS; c++) {
            MiaChannel *sch;
            int sg;

            sch = &e->song->ch[c];
            sg = (int)sch->scGroup;
            if (sch->scRole != MIA_SC_MASTER || sg < 1 || sg > MIA_GROUPS)
                continue;
            if (e->voice[c].alive && !e->voice[c].releasing && e->voice[c].env > 0)
                hot[sg - 1] = 1;
            else {
                int pv;

                for (pv = 0; pv < MIA_POLY - 1; pv++) {
                    if (e->poly[c][pv].alive && !e->poly[c][pv].releasing
                            && e->poly[c][pv].env > 0)
                        hot[sg - 1] = 1;
                }
            }
        }
        accL = 0;
        accR = 0;
        for (c = 0; c < MIA_CHANNELS; c++) {
            MiaVoice *slots[MIA_POLY];
            int ns;
            int si;
            int volTgt;
            int scTarget;
            long busL;
            long busR;

            long partL[MIA_SCENES];
            long partR[MIA_SCENES];

            busL = 0;
            busR = 0;
            for (scene = 0; scene < MIA_SCENES; scene++) {
                partL[scene] = 0;
                partR[scene] = 0;
            }
            slots[0] = &e->voice[c];
            ns = 1;
            for (si = 0; si < MIA_POLY - 1; si++)
                slots[ns++] = &e->poly[c][si];
            volTgt = e->song->ch[c].mixVol;
            e->mixVolCur[c] = (int)approach(e->mixVolCur[c], volTgt, 1);
            e->mixPanCur[c] = (int)approach(e->mixPanCur[c], e->song->ch[c].mixPan, 1);
            scTarget = 256;
            {
                MiaChannel *sch;
                int sg;

                sch = &e->song->ch[c];
                sg = (int)sch->scGroup;
                if (sch->scRole == MIA_SC_SLAVE && sg >= 1 && sg <= MIA_GROUPS && hot[sg - 1]) {
                    scTarget = 256 - (int)sch->scDepth;
                    if (scTarget < 0)
                        scTarget = 0;
                }
            }
            e->scCur[c] = (int)approach((long)e->scCur[c], (long)scTarget, 8);
            for (si = 0; si < ns; si++) {
            MiaVoice *v;
            long osc;
            long oscR;
            long s;
            long sL;
            long sR;
            int balL;
            int balR;
            int mixPan;
            long savedNote;
            long savedP4;
            int amp;
            int pan;
            int pitch;
            long gain;

            v = slots[si];
            tick_glide(v);
            /* While a note is simply holding, follow the row on screen
               so volume, pan, and P4 change without waiting to retrigger. */
            if (v->slideLeft <= 0 && v->alive && !v->tail && v->soundRow >= 0) {
                MiaChannel *ch;
                const MiaStep *heard;
                int len;
                int rr;

                ch = &e->song->ch[c];
                len = play_len(ch);
                rr = v->soundRow;
                if (rr >= len)
                    rr = len - 1;
                heard = &play_pat(ch)->step[rr];
                /* Ease onto the row. Snapping amp, pan, or pitch in one
                   sample is the click you hear while editing a sounding note. */
                v->curAmp = approach(v->curAmp, (long)heard->amp, 1);
                v->curPan = approach(v->curPan, (long)heard->pan, 1);
                v->curP4 = approach(v->curP4, (long)heard->p4, 1);
                /* Only the lead voice follows NT. N2 and N3 are other
                   oscillators and keep the pitch they were started on.
                   Chasing heard->note here pulled every voice onto the
                   first note within a few milliseconds. */
                if (si == 0 && heard->note > 0 && heard->note < 128) {
                    long want;

                    if (v->inst != MIA_NOISE && heard->hz > 0)
                        want = mia_note_q8_from_hz((int)heard->hz);
                    else
                        want = (long)heard->note * 256;
                    want = with_tune(e->song, ch, want, (int)v->scene);
                    v->curNoteQ8 = approach(v->curNoteQ8, want, 32);
                }
                hear_filter(v, e->song, ch, heard);
            }
            tick_env(v);
            if (!v->alive || v->env == 0)
                continue;
            savedNote = v->curNoteQ8;
            savedP4 = v->curP4;
            scene = clamp_scene((int)v->scene);
            if (bend[scene][c].pitch != 0) {
                pitch = (bend[scene][c].pitch * 12 * 256) / 255;
                v->curNoteQ8 = savedNote + pitch;
            }
            if (bend[scene][c].p4 != 0)
                v->curP4 = clamp_byte(savedP4 + bend[scene][c].p4);
            oscR = 0;
            {
                const short *useS;
                unsigned long useN;
                int useCh;
                int home;

                scene = clamp_scene((int)v->scene);
                useS = snap[scene][c];
                useN = snapN[scene][c];
                useCh = snapCh[scene][c] >= 2 ? 2 : 1;
                home = v->home;
                if (home < 0 || home >= MIA_CHANNELS)
                    home = c;
                if (v->zoneBank != 0 && e->song != 0 && v->zoneSlot < MIA_ZONES) {
                    const MiaZone *z;

                    z = (v->zoneBank == 2)
                        ? &e->song->kit[scene][home].zone[v->zoneSlot]
                        : &e->song->ch[home].zone[v->zoneSlot];
                    if (z->sample != 0 && z->sampleFrames != 0) {
                        useS = z->sample;
                        useN = z->sampleFrames;
                        useCh = z->sampleCh >= 2 ? 2 : 1;
                        v->wavDrum = (z->lo == z->hi) ? 1 : 0;
                        v->wavRoot = z->root;
                    }
                }
                osc = render_osc(e, v, useS, useN, useCh, &oscR);
                if (v->inst == MIA_WAV && useCh >= 2) {
                    osc = apply_filter(v, osc, bend[scene][c].cut * 40, 0);
                    oscR = apply_filter(v, oscR, bend[scene][c].cut * 40, 1);
                } else {
                    osc = apply_filter(v, osc, bend[scene][c].cut * 40, 0);
                    oscR = osc;
                }
                v->curNoteQ8 = savedNote;
                v->curP4 = savedP4;
                amp = clamp_byte(v->curAmp);
                pan = clamp_byte(v->curPan);
                if (bend[scene][c].vol != 0)
                    amp = clamp_byte((long)amp + bend[scene][c].vol);
                if (bend[scene][c].pan != 0)
                    pan = clamp_byte((long)pan + bend[scene][c].pan);
                gain = mia_audio_gain(amp);
                s = mul_shr(osc, v->env, 15);
                s = mul_shr(s, gain, 16);
                if (v->inst == MIA_WAV && useCh >= 2) {
                    long right;

                    right = mul_shr(oscR, v->env, 15);
                    right = mul_shr(right, gain, 16);
                    balance_stereo(pan, s, right, &sL, &sR);
                } else {
                    sL = mul_shr(s, (long)mia_pan_l[pan], 15);
                    sR = mul_shr(s, (long)mia_pan_r[pan], 15);
                }
            }
            /* Center pan on the mixer is unity, so an untouched fader
               does not change a song that was saved before the mixer. */
            mixPan = e->mixPanCur[c];
            if (mixPan < 0)
                mixPan = 0;
            if (mixPan > 255)
                mixPan = 255;
            if (mixPan <= 128) {
                balL = 256;
                balR = mixPan * 2;
            } else {
                balL = (255 - mixPan) * 2;
                balR = 256;
            }
            sL = mul_shr(sL, balL, 8);
            sR = mul_shr(sR, balR, 8);
            gain = mia_audio_gain(e->mixVolCur[c]);
            sL = mul_shr(sL, gain, 16);
            sR = mul_shr(sR, gain, 16);
            sL = mul_shr(sL, (long)e->scCur[c], 8);
            sR = mul_shr(sR, (long)e->scCur[c], 8);
            partL[scene] += sL;
            partR[scene] += sR;
            }
            {
                long oL;
                long oR;

                busL = 0;
                busR = 0;
                for (scene = 0; scene < MIA_SCENES; scene++) {
                    const MiaKit *ckit;

                    if (c >= MIA_KITS) {
                        busL += partL[scene];
                        busR += partR[scene];
                        continue;
                    }
                    ckit = &e->song->kit[scene][c];
                    oL = partL[scene];
                    oR = partR[scene];
                    if (ckit->choOn) {
                        chorus_stereo(e, scene, c, oL, oR,
                            (int)ckit->choDelay, (int)ckit->choDepth, (int)ckit->choSpeed,
                            (int)ckit->choMix, (int)ckit->choFb, (int)ckit->choWidth,
                            &oL, &oR);
                    }
                    if (ckit->dlyOn) {
                        delay_pingpong(e, scene, c, oL, oR,
                            (int)ckit->dlyMs, (int)ckit->dlyFb, (int)ckit->dlyMix,
                            &oL, &oR);
                    }
                    busL += oL;
                    busR += oR;
                }
                accL += busL;
                accR += busR;
            }
        }
        outL = mul_shr(accL, e->masterCur, 16);
        outR = mul_shr(accR, e->masterCur, 16);
        if (outL > 32767)
            outL = 32767;
        if (outL < -32767)
            outL = -32767;
        if (outR > 32767)
            outR = 32767;
        if (outR < -32767)
            outR = -32767;
        interleaved[i * 2] = (short)outL;
        interleaved[i * 2 + 1] = (short)outR;

        pos->mb_q16 += quot;
        pos->err += rem;
        if (pos->err >= 264600u) {
            pos->err -= 264600u;
            pos->mb_q16 += 1;
        }
    }
    if (!e->tempoLock && e->renderTempo != tempoIn)
        e->tempoLatch = e->renderTempo;
}

static void file_err(char *err, int errLen, const char *msg)
{
    int i;

    if (err == 0 || errLen < 1)
        return;
    for (i = 0; msg[i] != 0 && i < errLen - 1; i++)
        err[i] = msg[i];
    err[i] = 0;
}

static int wr_u8(unsigned char *d, long cap, long *n, unsigned int v)
{
    if (*n < 0 || *n >= cap)
        return 0;
    d[*n] = (unsigned char)v;
    *n += 1;
    return 1;
}

static int wr_u16(unsigned char *d, long cap, long *n, unsigned int v)
{
    if (!wr_u8(d, cap, n, (v >> 8) & 255u))
        return 0;
    return wr_u8(d, cap, n, v & 255u);
}

static int wr_u32(unsigned char *d, long cap, long *n, unsigned long v)
{
    if (!wr_u8(d, cap, n, (unsigned int)((v >> 24) & 255UL)))
        return 0;
    if (!wr_u8(d, cap, n, (unsigned int)((v >> 16) & 255UL)))
        return 0;
    if (!wr_u8(d, cap, n, (unsigned int)((v >> 8) & 255UL)))
        return 0;
    return wr_u8(d, cap, n, (unsigned int)(v & 255UL));
}

static int rd_u8(const unsigned char *s, long size, long *n, unsigned int *v)
{
    if (*n < 0 || *n >= size)
        return 0;
    *v = s[*n];
    *n += 1;
    return 1;
}

static int rd_u16(const unsigned char *s, long size, long *n, unsigned int *v)
{
    unsigned int hi;
    unsigned int lo;

    if (!rd_u8(s, size, n, &hi) || !rd_u8(s, size, n, &lo))
        return 0;
    *v = (hi << 8) | lo;
    return 1;
}

static int rd_u32(const unsigned char *s, long size, long *n, unsigned long *v)
{
    unsigned int b0;
    unsigned int b1;
    unsigned int b2;
    unsigned int b3;

    if (!rd_u8(s, size, n, &b0) || !rd_u8(s, size, n, &b1))
        return 0;
    if (!rd_u8(s, size, n, &b2) || !rd_u8(s, size, n, &b3))
        return 0;
    *v = ((unsigned long)b0 << 24) | ((unsigned long)b1 << 16)
        | ((unsigned long)b2 << 8) | (unsigned long)b3;
    return 1;
}

static int wr_zstr(unsigned char *d, long cap, long *n, const char *s, int len)
{
    int i;
    int end;

    end = 0;
    for (i = 0; i < len; i++) {
        unsigned int c;

        c = 0;
        if (!end && s != 0 && s[i] != 0)
            c = (unsigned char)s[i];
        else
            end = 1;
        if (!wr_u8(d, cap, n, c))
            return 0;
    }
    return 1;
}

static int rd_zstr(const unsigned char *s, long size, long *n, char *dst, int len)
{
    int i;
    unsigned int u;

    if (len < 1)
        return 0;
    for (i = 0; i < len; i++) {
        if (!rd_u8(s, size, n, &u))
            return 0;
        dst[i] = (char)u;
    }
    dst[len - 1] = 0;
    return 1;
}

static void file_err(char *err, int errLen, const char *msg);

static long sample_cap(void)
{
    return 30L * (long)MIA_RATE;
}

/* 4 range bytes, 32 name bytes, frame count, channel count, then the PCM. */
static long zone_bytes(const MiaZone *z, int *tooLong)
{
    long frames;
    int span;

    frames = 0;
    if (z->sample != 0)
        frames = (long)z->sampleFrames;
    if (frames < 0)
        frames = 0;
    if (frames > sample_cap()) {
        if (tooLong != 0)
            *tooLong = 1;
        return 0;
    }
    span = sample_span(z->sampleCh);
    return 41L + frames * (long)span * 2L;
}

static long zone_bank_bytes(const MiaZone *z, int *tooLong)
{
    long n;
    int i;

    n = 0;
    for (i = 0; i < MIA_ZONES; i++) {
        long one;

        one = zone_bytes(&z[i], tooLong);
        if (tooLong != 0 && *tooLong)
            return 0;
        n += one;
    }
    return n;
}

static int wr_zone(unsigned char *dst, long cap, long *n, const MiaZone *z)
{
    unsigned long frames;
    unsigned long k;
    int i;
    int span;

    if (!wr_u8(dst, cap, n, z->lo))
        return 0;
    if (!wr_u8(dst, cap, n, z->hi))
        return 0;
    if (!wr_u8(dst, cap, n, z->root))
        return 0;
    if (!wr_u8(dst, cap, n, z->drum))
        return 0;
    for (i = 0; i < 32; i++) {
        if (!wr_u8(dst, cap, n, (unsigned char)z->fileName[i]))
            return 0;
    }
    frames = 0;
    if (z->sample != 0)
        frames = z->sampleFrames;
    if (!wr_u32(dst, cap, n, frames))
        return 0;
    span = frames == 0 ? 1 : sample_span(z->sampleCh);
    if (!wr_u8(dst, cap, n, (unsigned char)span))
        return 0;
    frames *= (unsigned long)span;
    for (k = 0; k < frames; k++) {
        if (!wr_u16(dst, cap, n, (unsigned int)z->sample[k] & 0xFFFFu))
            return 0;
    }
    return 1;
}

static int rd_zone(const unsigned char *src, long size, long *n, MiaZone *z,
    char *err, int errLen)
{
    unsigned int u;
    unsigned long frames;
    unsigned long k;
    int span;
    int i;
    short *pcm;

    if (!rd_u8(src, size, n, &u))
        return 0;
    z->lo = (unsigned char)u;
    if (!rd_u8(src, size, n, &u))
        return 0;
    z->hi = (unsigned char)u;
    if (!rd_u8(src, size, n, &u))
        return 0;
    z->root = (unsigned char)u;
    if (!rd_u8(src, size, n, &u))
        return 0;
    z->drum = u ? 1 : 0;
    for (i = 0; i < 32; i++) {
        if (!rd_u8(src, size, n, &u))
            return 0;
        z->fileName[i] = (char)u;
    }
    z->fileName[31] = 0;
    if (!rd_u32(src, size, n, &frames))
        return 0;
    if (!rd_u8(src, size, n, &u))
        return 0;
    span = (u >= 2) ? 2 : 1;
    if (frames > (unsigned long)sample_cap()) {
        file_err(err, errLen, "A sample is too long");
        return 0;
    }
    z->sample = 0;
    z->sampleFrames = 0;
    z->sampleCh = (unsigned char)span;
    if (frames == 0)
        return 1;
    pcm = (short *)malloc(frames * (unsigned long)span * sizeof(short));
    if (pcm == 0) {
        file_err(err, errLen, "Not enough memory");
        return 0;
    }
    for (k = 0; k < frames * (unsigned long)span; k++) {
        int s16;

        if (!rd_u16(src, size, n, &u)) {
            free(pcm);
            file_err(err, errLen, "That file is incomplete");
            return 0;
        }
        s16 = (int)u;
        if (s16 >= 32768)
            s16 -= 65536;
        pcm[k] = (short)s16;
    }
    z->sample = pcm;
    z->sampleFrames = frames;
    return 1;
}

static int eu8(unsigned char *d, long cap, long *n, unsigned int v, int count)
{
    if (count) {
        *n += 1;
        return 1;
    }
    return wr_u8(d, cap, n, v);
}

static int eu16(unsigned char *d, long cap, long *n, unsigned int v, int count)
{
    if (!eu8(d, cap, n, (v >> 8) & 255u, count))
        return 0;
    return eu8(d, cap, n, v & 255u, count);
}

static int eu32(unsigned char *d, long cap, long *n, unsigned long v, int count)
{
    if (!eu16(d, cap, n, (unsigned int)((v >> 16) & 65535ul), count))
        return 0;
    return eu16(d, cap, n, (unsigned int)(v & 65535ul), count);
}

static int pcm_is_own(const short *sample, unsigned long frames, const short *base)
{
    if (sample == 0 || frames == 0)
        return 0;
    return sample != base;
}

/* Scenes after the first. A sample that still points at scene 1 is not
   written again. Version 23 and earlier copy scene 1 onto the rest. */
static int emit_later_scenes(const MiaSong *song, unsigned char *dst, long cap,
    long *n, int count)
{
    int s;
    int i;
    int z;
    int li;

    for (s = 1; s < MIA_SCENES; s++) {
        for (i = 0; i < MIA_KITS; i++) {
            const MiaKit *kit;
            const MiaKit *base;
            unsigned long frames;
            int span;
            int own;
            int k;

            kit = &song->kit[s][i];
            base = &song->kit[0][i];
            frames = 0;
            if (kit->sample != 0)
                frames = kit->sampleFrames;
            if ((long)frames > sample_cap())
                return 0;
            span = sample_span(kit->sampleCh);
            own = pcm_is_own(kit->sample, frames, base->sample);
            if (!eu8(dst, cap, n, kit->used, count)
                    || !eu8(dst, cap, n, kit->instrument, count)
                    || !eu8(dst, cap, n, (unsigned char)kit->tune, count)
                    || !eu8(dst, cap, n, kit->filt, count)
                    || !eu16(dst, cap, n, kit->cut, count)
                    || !eu8(dst, cap, n, kit->voices, count)
                    || !eu16(dst, cap, n, kit->adsrA, count)
                    || !eu16(dst, cap, n, kit->adsrD, count)
                    || !eu8(dst, cap, n, kit->adsrS, count)
                    || !eu16(dst, cap, n, kit->adsrR, count))
                return 0;
            for (k = 0; k < 32; k++) {
                if (!eu8(dst, cap, n, (unsigned char)kit->fileName[k], count))
                    return 0;
            }
            if (!eu32(dst, cap, n, frames, count)
                    || !eu8(dst, cap, n, (unsigned int)span, count)
                    || !eu8(dst, cap, n, own ? 1u : 0u, count))
                return 0;
            if (own) {
                unsigned long ns;

                ns = frames * (unsigned long)span;
                if (count) {
                    if (*n > 2000000000L - (long)ns * 2L)
                        return 0;
                    *n += (long)ns * 2L;
                } else {
                    for (k = 0; k < (long)ns; k++) {
                        if (!eu16(dst, cap, n, (unsigned int)kit->sample[k] & 0xFFFFu, 0))
                            return 0;
                    }
                }
            }
            for (li = 0; li < MIA_KIT_LFOS; li++) {
                const MiaLfo *lfo;

                lfo = &kit->lfo[li];
                if (!eu8(dst, cap, n, lfo->shape, count)
                        || !eu8(dst, cap, n, lfo->mode, count)
                        || !eu8(dst, cap, n, lfo->dest, count)
                        || !eu8(dst, cap, n, lfo->depth, count)
                        || !eu8(dst, cap, n, lfo->track, count)
                        || !eu16(dst, cap, n, lfo->ms, count)
                        || !eu16(dst, cap, n, lfo->barsQ, count))
                    return 0;
            }
            for (li = 0; li < MIA_KIT_ENVS; li++) {
                const MiaEnv *env;

                env = &kit->env[li];
                if (!eu8(dst, cap, n, env->track, count)
                        || !eu8(dst, cap, n, env->dest, count)
                        || !eu8(dst, cap, n, env->depth, count)
                        || !eu16(dst, cap, n, env->atkMs, count)
                        || !eu16(dst, cap, n, env->decMs, count)
                        || !eu8(dst, cap, n, env->susLvl, count)
                        || !eu16(dst, cap, n, env->relMs, count)
                        || !eu8(dst, cap, n, kit->envLfo[li], count))
                    return 0;
            }
            if (!eu16(dst, cap, n, kit->wtIndex, count)
                    || !eu8(dst, cap, n, kit->choDelay, count)
                    || !eu8(dst, cap, n, kit->choDepth, count)
                    || !eu8(dst, cap, n, kit->choSpeed, count)
                    || !eu8(dst, cap, n, kit->choMix, count)
                    || !eu8(dst, cap, n, kit->choFb, count)
                    || !eu8(dst, cap, n, kit->choWidth, count)
                    || !eu8(dst, cap, n, kit->wavRoot, count)
                    || !eu16(dst, cap, n, kit->wavLoopLo, count)
                    || !eu16(dst, cap, n, kit->wavLoopHi, count)
                    || !eu16(dst, cap, n, kit->wavFade, count)
                    || !eu8(dst, cap, n, kit->choOn, count)
                    || !eu8(dst, cap, n, kit->dlyOn, count)
                    || !eu16(dst, cap, n, kit->dlyMs, count)
                    || !eu8(dst, cap, n, kit->dlyFb, count)
                    || !eu8(dst, cap, n, kit->dlyMix, count))
                return 0;
            for (z = 0; z < MIA_ZONES; z++) {
                const MiaZone *zone;
                unsigned long zf;
                int zspan;
                int zown;

                zone = &kit->zone[z];
                zf = 0;
                if (zone->sample != 0)
                    zf = zone->sampleFrames;
                if ((long)zf > sample_cap())
                    return 0;
                zspan = zf == 0 ? 1 : sample_span(zone->sampleCh);
                zown = pcm_is_own(zone->sample, zf, base->zone[z].sample);
                if (!eu8(dst, cap, n, zone->lo, count)
                        || !eu8(dst, cap, n, zone->hi, count)
                        || !eu8(dst, cap, n, zone->root, count)
                        || !eu8(dst, cap, n, zone->drum, count))
                    return 0;
                for (k = 0; k < 32; k++) {
                    if (!eu8(dst, cap, n, (unsigned char)zone->fileName[k], count))
                        return 0;
                }
                if (!eu32(dst, cap, n, zf, count)
                        || !eu8(dst, cap, n, (unsigned int)zspan, count)
                        || !eu8(dst, cap, n, zown ? 1u : 0u, count))
                    return 0;
                if (zown) {
                    unsigned long ns;

                    ns = zf * (unsigned long)zspan;
                    if (count) {
                        if (*n > 2000000000L - (long)ns * 2L)
                            return 0;
                        *n += (long)ns * 2L;
                    } else {
                        for (k = 0; k < (long)ns; k++) {
                            if (!eu16(dst, cap, n, (unsigned int)zone->sample[k] & 0xFFFFu, 0))
                                return 0;
                        }
                    }
                }
            }
        }
    }
    return 1;
}

static void clone_scene_kits(MiaSong *song)
{
    int s;
    int i;

    for (s = 1; s < MIA_SCENES; s++) {
        for (i = 0; i < MIA_KITS; i++)
            song->kit[s][i] = song->kit[0][i];
    }
}

static int rd_later_scenes(MiaSong *dst, const unsigned char *src, long size,
    long *at, char *err, int errLen)
{
    int s;
    int i;
    int z;
    int li;
    unsigned int u;

    for (s = 1; s < MIA_SCENES; s++) {
        for (i = 0; i < MIA_KITS; i++) {
            MiaKit *kit;
            MiaKit *base;
            unsigned long frames;
            int span;
            int own;
            int k;
            int tune;

            kit = &dst->kit[s][i];
            base = &dst->kit[0][i];
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->used = u ? 1 : 0;
            if (!rd_u8(src, size, at, &u))
                return 0;
            if (u >= MIA_INST_COUNT)
                u = 0;
            kit->instrument = (unsigned char)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            tune = (int)(signed char)u;
            if (tune < -48)
                tune = -48;
            if (tune > 48)
                tune = 48;
            kit->tune = (signed char)tune;
            if (!rd_u8(src, size, at, &u))
                return 0;
            if (u > 2)
                u = 0;
            kit->filt = (unsigned char)u;
            if (!rd_u16(src, size, at, &u))
                return 0;
            kit->cut = (unsigned short)(u > 20000 ? 20000 : u);
            if (!rd_u8(src, size, at, &u))
                return 0;
            if (u < 1)
                u = 1;
            if (u > MIA_POLY)
                u = MIA_POLY;
            kit->voices = (unsigned char)u;
            if (!rd_u16(src, size, at, &u))
                return 0;
            kit->adsrA = (unsigned short)(u > 4000 ? 4000 : u);
            if (!rd_u16(src, size, at, &u))
                return 0;
            kit->adsrD = (unsigned short)(u > 4000 ? 4000 : u);
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->adsrS = (unsigned char)u;
            if (!rd_u16(src, size, at, &u))
                return 0;
            kit->adsrR = (unsigned short)(u > MIA_REL_MAX_MS ? MIA_REL_MAX_MS : u);
            for (k = 0; k < 32; k++) {
                if (!rd_u8(src, size, at, &u))
                    return 0;
                kit->fileName[k] = (char)u;
            }
            kit->fileName[31] = 0;
            if (!rd_u32(src, size, at, &frames))
                return 0;
            if ((long)frames > sample_cap()) {
                file_err(err, errLen, "A sample is too long");
                return 0;
            }
            if (!rd_u8(src, size, at, &u))
                return 0;
            span = (u >= 2) ? 2 : 1;
            kit->sampleCh = (unsigned char)span;
            kit->sampleFrames = frames;
            if (!rd_u8(src, size, at, &u))
                return 0;
            own = u ? 1 : 0;
            kit->sample = 0;
            if (!own)
                kit->sample = base->sample;
            else if (frames > 0) {
                short *pcm;
                unsigned long ns;

                ns = frames * (unsigned long)span;
                pcm = (short *)malloc(ns * sizeof(short));
                if (pcm == 0) {
                    file_err(err, errLen, "Not enough memory");
                    return 0;
                }
                for (k = 0; k < (long)ns; k++) {
                    int s16;

                    if (!rd_u16(src, size, at, &u)) {
                        free(pcm);
                        file_err(err, errLen, "That file is incomplete");
                        return 0;
                    }
                    s16 = (int)u;
                    if (s16 >= 32768)
                        s16 -= 65536;
                    pcm[k] = (short)s16;
                }
                kit->sample = pcm;
            }
            for (li = 0; li < MIA_KIT_LFOS; li++) {
                MiaLfo *lfo;

                lfo = &kit->lfo[li];
                if (!rd_u8(src, size, at, &u))
                    return 0;
                lfo->shape = (unsigned char)(u & 3u);
                if (!rd_u8(src, size, at, &u))
                    return 0;
                lfo->mode = u ? MIA_LFO_BAR : MIA_LFO_MS;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                if (u > MIA_DEST_LFO)
                    u = 0;
                lfo->dest = (unsigned char)u;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                lfo->depth = (unsigned char)u;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                lfo->track = (unsigned char)u;
                if (!rd_u16(src, size, at, &u))
                    return 0;
                lfo->ms = (unsigned short)u;
                if (!rd_u16(src, size, at, &u))
                    return 0;
                lfo->barsQ = (unsigned short)u;
            }
            for (li = 0; li < MIA_KIT_ENVS; li++) {
                MiaEnv *env;

                env = &kit->env[li];
                if (!rd_u8(src, size, at, &u))
                    return 0;
                env->track = (unsigned char)u;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                if (u > MIA_DEST_LFO_RATE)
                    u = 0;
                env->dest = (unsigned char)u;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                env->depth = (unsigned char)u;
                if (!rd_u16(src, size, at, &u))
                    return 0;
                env->atkMs = (unsigned short)(u > 4000 ? 4000 : u);
                if (!rd_u16(src, size, at, &u))
                    return 0;
                env->decMs = (unsigned short)(u > 4000 ? 4000 : u);
                if (!rd_u8(src, size, at, &u))
                    return 0;
                env->susLvl = (unsigned char)u;
                if (!rd_u16(src, size, at, &u))
                    return 0;
                if (u == MIA_GATE_HOLD)
                    u = 0;
                env->relMs = (unsigned short)u;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                if (u >= MIA_KIT_LFOS)
                    u = 0;
                kit->envLfo[li] = (unsigned char)u;
            }
            if (!rd_u16(src, size, at, &u))
                return 0;
            kit->wtIndex = (unsigned short)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->choDelay = (unsigned char)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->choDepth = (unsigned char)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->choSpeed = (unsigned char)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->choMix = (unsigned char)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->choFb = (unsigned char)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->choWidth = (unsigned char)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            if (u < 1 || u > 127)
                u = 60;
            kit->wavRoot = (unsigned char)u;
            if (!rd_u16(src, size, at, &u))
                return 0;
            if (u > 10000)
                u = 10000;
            kit->wavLoopLo = (unsigned short)u;
            if (!rd_u16(src, size, at, &u))
                return 0;
            if (u > 10000)
                u = 10000;
            kit->wavLoopHi = (unsigned short)u;
            if (!rd_u16(src, size, at, &u))
                return 0;
            if (u > 1000)
                u = 1000;
            kit->wavFade = (unsigned short)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->choOn = u ? 1 : 0;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->dlyOn = u ? 1 : 0;
            if (!rd_u16(src, size, at, &u))
                return 0;
            if (u < 2)
                u = 2;
            if (u > 1000)
                u = 1000;
            kit->dlyMs = (unsigned short)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->dlyFb = (unsigned char)u;
            if (!rd_u8(src, size, at, &u))
                return 0;
            kit->dlyMix = (unsigned char)u;
            for (z = 0; z < MIA_ZONES; z++) {
                MiaZone *zone;
                unsigned long zf;
                int zspan;
                int zown;

                zone = &kit->zone[z];
                if (!rd_u8(src, size, at, &u))
                    return 0;
                zone->lo = (unsigned char)u;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                zone->hi = (unsigned char)u;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                zone->root = (unsigned char)u;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                zone->drum = u ? 1 : 0;
                for (k = 0; k < 32; k++) {
                    if (!rd_u8(src, size, at, &u))
                        return 0;
                    zone->fileName[k] = (char)u;
                }
                zone->fileName[31] = 0;
                if (!rd_u32(src, size, at, &zf))
                    return 0;
                if ((long)zf > sample_cap()) {
                    file_err(err, errLen, "A sample is too long");
                    return 0;
                }
                if (!rd_u8(src, size, at, &u))
                    return 0;
                zspan = (u >= 2) ? 2 : 1;
                zone->sampleCh = (unsigned char)zspan;
                zone->sampleFrames = zf;
                if (!rd_u8(src, size, at, &u))
                    return 0;
                zown = u ? 1 : 0;
                zone->sample = 0;
                if (!zown)
                    zone->sample = base->zone[z].sample;
                else if (zf > 0) {
                    short *pcm;
                    unsigned long ns;

                    ns = zf * (unsigned long)zspan;
                    pcm = (short *)malloc(ns * sizeof(short));
                    if (pcm == 0) {
                        file_err(err, errLen, "Not enough memory");
                        return 0;
                    }
                    for (k = 0; k < (long)ns; k++) {
                        int s16;

                        if (!rd_u16(src, size, at, &u)) {
                            free(pcm);
                            file_err(err, errLen, "That file is incomplete");
                            return 0;
                        }
                        s16 = (int)u;
                        if (s16 >= 32768)
                            s16 -= 65536;
                        pcm[k] = (short)s16;
                    }
                    zone->sample = pcm;
                }
            }
        }
    }
    return 1;
}

long mia_song_bytes(const MiaSong *song)
{
    long n;
    int i;
    unsigned long frames;

    if (song == 0)
        return -1;
    n = 12;
    n += (long)MIA_CHANNELS * (54L + (long)MIA_PATTERNS * (2L + (long)MIA_MAX_ROWS * 20L));
    n += (long)MIA_LFOS * 9;
    n += (long)MIA_ENVS * 10;
    n += MIA_GROUPS;
    n += (long)MIA_SCENES * (long)MIA_CHANNELS;
    /* Version 12 appendix: chords, voices, ADSR, chains, kits. */
    n += 1;
    n += (long)MIA_CHANNELS * (1L + 2 + 2 + 1 + 2 + 1 + 1
        + (long)MIA_CHAIN * 2L
        + (long)MIA_PATTERNS
        + (long)MIA_PATTERNS * (long)MIA_MAX_ROWS * 2L);
    n += (long)MIA_KITS * (1 + 1 + 1 + 1 + 2 + 1 + 2 + 2 + 1 + 2 + 32 + 4 + 1);
    n += (long)MIA_KITS * ((long)MIA_KIT_LFOS * 9L + (long)MIA_KIT_ENVS * 11L);
    n += (long)MIA_KITS * 21L;
    n += MIA_KEEP_DIR + MIA_KEEP_FILE + MIA_KEEP_DIR + MIA_KEEP_PROJ;
    for (i = 0; i < MIA_CHANNELS; i++) {
        frames = 0;
        if (song->ch[i].sample != 0)
            frames = song->ch[i].sampleFrames;
        if ((long)frames > sample_cap())
            return -1;
        if (n > 2000000000L - (long)frames * (long)sample_span(song->ch[i].sampleCh) * 2L)
            return -1;
        n += (long)frames * (long)sample_span(song->ch[i].sampleCh) * 2L;
    }
    for (i = 0; i < MIA_KITS; i++) {
        frames = 0;
        if (song->kit[0][i].sample != 0)
            frames = song->kit[0][i].sampleFrames;
        if ((long)frames > sample_cap())
            return -1;
        if (n > 2000000000L - (long)frames * (long)sample_span(song->kit[0][i].sampleCh) * 2L)
            return -1;
        n += (long)frames * (long)sample_span(song->kit[0][i].sampleCh) * 2L;
    }
    /* Version 22: the sample folder, then every keyed sample. */
    n += MIA_KEEP_DIR;
    {
        int tooLong;
        int b;
        long add;

        tooLong = 0;
        for (b = 0; b < MIA_CHANNELS; b++) {
            add = zone_bank_bytes(song->ch[b].zone, &tooLong);
            if (tooLong || add < 0 || n > 2000000000L - add)
                return -1;
            n += add;
        }
        for (b = 0; b < MIA_KITS; b++) {
            add = zone_bank_bytes(song->kit[0][b].zone, &tooLong);
            if (tooLong || add < 0 || n > 2000000000L - add)
                return -1;
            n += add;
        }
    }
    /* Version 23: mute and solo for every scene. */
    n += (long)MIA_SCENES * (long)MIA_CHANNELS * 2L;
    /* Version 24: the other scenes' instruments. */
    {
        long extra;

        extra = 0;
        if (!emit_later_scenes(song, 0, 0, &extra, 1))
            return -1;
        if (n > 2000000000L - extra)
            return -1;
        n += extra;
    }
    /* Version 25: BPM for every scene. */
    n += (long)MIA_SCENES * 2L;
    return n;
}

int mia_song_export(const MiaSong *song, unsigned char *dst, long cap)
{
    long n;
    long need;
    int i;
    int r;
    int k;
    int p;
    unsigned long frames;
    char name[32];

    need = mia_song_bytes(song);
    if (need < 0 || dst == 0 || cap < need)
        return -1;
    n = 0;
    if (!wr_u32(dst, cap, &n, 0x4D696153UL))
        return -1;
    if (!wr_u16(dst, cap, &n, 25))
        return -1;
    if (!wr_u8(dst, cap, &n, song->master))
        return -1;
    if (!wr_u16(dst, cap, &n, song->slideMs))
        return -1;
    if (!wr_u8(dst, cap, &n, 0))
        return -1;
    if (!wr_u16(dst, cap, &n, song->tempo))
        return -1;
    for (i = 0; i < MIA_CHANNELS; i++) {
        frames = 0;
        if (song->ch[i].sample != 0)
            frames = song->ch[i].sampleFrames;
        if (!wr_u8(dst, cap, &n, song->ch[i].instrument))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].divIndex))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].mute))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].hzMode ? 1 : 0))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].mixVol))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].mixPan))
            return -1;
        if (!wr_u8(dst, cap, &n, (unsigned char)song->ch[i].tune))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].instFilt))
            return -1;
        if (!wr_u16(dst, cap, &n, song->ch[i].instCut))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].muteGroup))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].scRole))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].scGroup))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].scDepth))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].editPat))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].playPat))
            return -1;
        if (!wr_u8(dst, cap, &n, song->ch[i].nextPat))
            return -1;
        for (k = 0; k < 31; k++)
            name[k] = song->ch[i].fileName[k];
        name[31] = 0;
        for (k = 0; k < 32; k++) {
            if (!wr_u8(dst, cap, &n, (unsigned char)name[k]))
                return -1;
        }
        if (!wr_u32(dst, cap, &n, frames))
            return -1;
        if (!wr_u8(dst, cap, &n, (unsigned char)sample_span(song->ch[i].sampleCh)))
            return -1;
        for (p = 0; p < MIA_PATTERNS; p++) {
            const MiaPattern *pat;

            pat = &song->ch[i].pat[p];
            if (!wr_u16(dst, cap, &n, pat->length))
                return -1;
            for (r = 0; r < MIA_MAX_ROWS; r++) {
                const MiaStep *st;
                int slot;

                st = &pat->step[r];
                if (!wr_u8(dst, cap, &n, st->note))
                    return -1;
                if (!wr_u8(dst, cap, &n, st->amp))
                    return -1;
                if (!wr_u8(dst, cap, &n, st->pan))
                    return -1;
                if (!wr_u8(dst, cap, &n, st->p4))
                    return -1;
                if (!wr_u8(dst, cap, &n, st->atk))
                    return -1;
                if (!wr_u16(dst, cap, &n, st->sus))
                    return -1;
                if (!wr_u16(dst, cap, &n, st->dur))
                    return -1;
                if (!wr_u16(dst, cap, &n, st->hz))
                    return -1;
                for (slot = 0; slot < MIA_CMDS; slot++) {
                    if (!wr_u8(dst, cap, &n, st->cmd[slot]))
                        return -1;
                    if (!wr_u8(dst, cap, &n, st->cmdArg[slot]))
                        return -1;
                }
                if (!wr_u8(dst, cap, &n, st->filt))
                    return -1;
                if (!wr_u16(dst, cap, &n, st->cut))
                    return -1;
            }
        }
    }
    for (i = 0; i < MIA_LFOS; i++) {
        const MiaLfo *lfo;

        lfo = &song->lfo[i];
        if (!wr_u8(dst, cap, &n, lfo->shape))
            return -1;
        if (!wr_u8(dst, cap, &n, lfo->mode))
            return -1;
        if (!wr_u8(dst, cap, &n, lfo->dest))
            return -1;
        if (!wr_u8(dst, cap, &n, lfo->depth))
            return -1;
        if (!wr_u8(dst, cap, &n, lfo->track))
            return -1;
        if (!wr_u16(dst, cap, &n, lfo->ms))
            return -1;
        if (!wr_u16(dst, cap, &n, lfo->barsQ))
            return -1;
    }
    for (i = 0; i < MIA_ENVS; i++) {
        const MiaEnv *env;

        env = &song->env[i];
        if (!wr_u8(dst, cap, &n, env->track))
            return -1;
        if (!wr_u8(dst, cap, &n, env->dest))
            return -1;
        if (!wr_u8(dst, cap, &n, env->depth))
            return -1;
        if (!wr_u16(dst, cap, &n, env->atkMs))
            return -1;
        if (!wr_u16(dst, cap, &n, env->decMs))
            return -1;
        if (!wr_u8(dst, cap, &n, env->susLvl))
            return -1;
        if (!wr_u16(dst, cap, &n, env->relMs))
            return -1;
    }
    for (i = 0; i < MIA_GROUPS; i++) {
        if (!wr_u8(dst, cap, &n, song->groupPoly[i]))
            return -1;
    }
    for (i = 0; i < MIA_SCENES; i++) {
        for (k = 0; k < MIA_CHANNELS; k++) {
            if (!wr_u8(dst, cap, &n, song->scenePat[i][k]))
                return -1;
        }
    }
    for (i = 0; i < MIA_CHANNELS; i++) {
        frames = 0;
        if (song->ch[i].sample != 0)
            frames = song->ch[i].sampleFrames;
        frames *= (unsigned long)sample_span(song->ch[i].sampleCh);
        for (k = 0; k < (long)frames; k++) {
            unsigned int u;

            u = (unsigned int)song->ch[i].sample[k] & 0xFFFFu;
            if (!wr_u16(dst, cap, &n, u))
                return -1;
        }
    }
    if (!wr_u8(dst, cap, &n, song->curScene))
        return -1;
    for (i = 0; i < MIA_CHANNELS; i++) {
        const MiaChannel *ch;

        ch = &song->ch[i];
        if (!wr_u8(dst, cap, &n, ch->voices))
            return -1;
        if (!wr_u16(dst, cap, &n, ch->adsrA))
            return -1;
        if (!wr_u16(dst, cap, &n, ch->adsrD))
            return -1;
        if (!wr_u8(dst, cap, &n, ch->adsrS))
            return -1;
        if (!wr_u16(dst, cap, &n, ch->adsrR))
            return -1;
        if (!wr_u8(dst, cap, &n, ch->chainRow))
            return -1;
        if (!wr_u8(dst, cap, &n, ch->chainLeft))
            return -1;
        for (k = 0; k < MIA_CHAIN; k++) {
            if (!wr_u8(dst, cap, &n, ch->chain[k].pat))
                return -1;
            if (!wr_u8(dst, cap, &n, ch->chain[k].times))
                return -1;
        }
        for (p = 0; p < MIA_PATTERNS; p++) {
            if (!wr_u8(dst, cap, &n, ch->pat[p].kit))
                return -1;
        }
        for (p = 0; p < MIA_PATTERNS; p++) {
            for (r = 0; r < MIA_MAX_ROWS; r++) {
                if (!wr_u8(dst, cap, &n, ch->pat[p].step[r].chord[0]))
                    return -1;
                if (!wr_u8(dst, cap, &n, ch->pat[p].step[r].chord[1]))
                    return -1;
            }
        }
    }
    for (i = 0; i < MIA_KITS; i++) {
        const MiaKit *kit;

        kit = &song->kit[0][i];
        frames = 0;
        if (kit->sample != 0)
            frames = kit->sampleFrames;
        if (!wr_u8(dst, cap, &n, kit->used))
            return -1;
        if (!wr_u8(dst, cap, &n, kit->instrument))
            return -1;
        if (!wr_u8(dst, cap, &n, (unsigned char)kit->tune))
            return -1;
        if (!wr_u8(dst, cap, &n, kit->filt))
            return -1;
        if (!wr_u16(dst, cap, &n, kit->cut))
            return -1;
        if (!wr_u8(dst, cap, &n, kit->voices))
            return -1;
        if (!wr_u16(dst, cap, &n, kit->adsrA))
            return -1;
        if (!wr_u16(dst, cap, &n, kit->adsrD))
            return -1;
        if (!wr_u8(dst, cap, &n, kit->adsrS))
            return -1;
        if (!wr_u16(dst, cap, &n, kit->adsrR))
            return -1;
        for (k = 0; k < 32; k++) {
            if (!wr_u8(dst, cap, &n, (unsigned char)kit->fileName[k]))
                return -1;
        }
        if (!wr_u32(dst, cap, &n, frames))
            return -1;
        if (!wr_u8(dst, cap, &n, (unsigned char)sample_span(song->kit[0][i].sampleCh)))
            return -1;
    }
    for (i = 0; i < MIA_KITS; i++) {
        frames = 0;
        if (song->kit[0][i].sample != 0)
            frames = song->kit[0][i].sampleFrames;
        frames *= (unsigned long)sample_span(song->kit[0][i].sampleCh);
        for (k = 0; k < (long)frames; k++) {
            unsigned int u;

            u = (unsigned int)song->kit[0][i].sample[k] & 0xFFFFu;
            if (!wr_u16(dst, cap, &n, u))
                return -1;
        }
    }
    for (i = 0; i < MIA_KITS; i++) {
        int li;

        for (li = 0; li < MIA_KIT_LFOS; li++) {
            const MiaLfo *lfo;

            lfo = &song->kit[0][i].lfo[li];
            if (!wr_u8(dst, cap, &n, lfo->shape))
                return -1;
            if (!wr_u8(dst, cap, &n, lfo->mode))
                return -1;
            if (!wr_u8(dst, cap, &n, lfo->dest))
                return -1;
            if (!wr_u8(dst, cap, &n, lfo->depth))
                return -1;
            if (!wr_u8(dst, cap, &n, lfo->track))
                return -1;
            if (!wr_u16(dst, cap, &n, lfo->ms))
                return -1;
            if (!wr_u16(dst, cap, &n, lfo->barsQ))
                return -1;
        }
        for (li = 0; li < MIA_KIT_ENVS; li++) {
            const MiaEnv *env;

            env = &song->kit[0][i].env[li];
            if (!wr_u8(dst, cap, &n, env->track))
                return -1;
            if (!wr_u8(dst, cap, &n, env->dest))
                return -1;
            if (!wr_u8(dst, cap, &n, env->depth))
                return -1;
            if (!wr_u16(dst, cap, &n, env->atkMs))
                return -1;
            if (!wr_u16(dst, cap, &n, env->decMs))
                return -1;
            if (!wr_u8(dst, cap, &n, env->susLvl))
                return -1;
            if (!wr_u16(dst, cap, &n, env->relMs))
                return -1;
            if (!wr_u8(dst, cap, &n, song->kit[0][i].envLfo[li]))
                return -1;
        }
        if (!wr_u16(dst, cap, &n, song->kit[0][i].wtIndex))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].choDelay))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].choDepth))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].choSpeed))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].choMix))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].choFb))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].choWidth))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].wavRoot))
            return -1;
        if (!wr_u16(dst, cap, &n, song->kit[0][i].wavLoopLo))
            return -1;
        if (!wr_u16(dst, cap, &n, song->kit[0][i].wavLoopHi))
            return -1;
        if (!wr_u16(dst, cap, &n, song->kit[0][i].wavFade))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].choOn))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].dlyOn))
            return -1;
        if (!wr_u16(dst, cap, &n, song->kit[0][i].dlyMs))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].dlyFb))
            return -1;
        if (!wr_u8(dst, cap, &n, song->kit[0][i].dlyMix))
            return -1;
    }
    if (!wr_zstr(dst, cap, &n, song->exportDir, MIA_KEEP_DIR))
        return -1;
    if (!wr_zstr(dst, cap, &n, song->exportName, MIA_KEEP_FILE))
        return -1;
    if (!wr_zstr(dst, cap, &n, song->projectDir, MIA_KEEP_DIR))
        return -1;
    if (!wr_zstr(dst, cap, &n, song->projectName, MIA_KEEP_PROJ))
        return -1;
    if (!wr_zstr(dst, cap, &n, song->sampleDir, MIA_KEEP_DIR))
        return -1;
    for (i = 0; i < MIA_CHANNELS; i++) {
        for (k = 0; k < MIA_ZONES; k++) {
            if (!wr_zone(dst, cap, &n, &song->ch[i].zone[k]))
                return -1;
        }
    }
    for (i = 0; i < MIA_KITS; i++) {
        for (k = 0; k < MIA_ZONES; k++) {
            if (!wr_zone(dst, cap, &n, &song->kit[0][i].zone[k]))
                return -1;
        }
    }
    for (i = 0; i < MIA_SCENES; i++) {
        for (k = 0; k < MIA_CHANNELS; k++) {
            if (!wr_u8(dst, cap, &n, song->sceneMute[i][k] ? 1 : 0))
                return -1;
        }
    }
    for (i = 0; i < MIA_SCENES; i++) {
        for (k = 0; k < MIA_CHANNELS; k++) {
            if (!wr_u8(dst, cap, &n, song->sceneSolo[i][k] ? 1 : 0))
                return -1;
        }
    }
    if (!emit_later_scenes(song, dst, cap, &n, 0))
        return -1;
    for (i = 0; i < MIA_SCENES; i++) {
        unsigned int t;

        t = song->sceneTempo[i];
        if (t < 2000u)
            t = 2000u;
        if (t > 40000u)
            t = 40000u;
        if (!wr_u16(dst, cap, &n, t))
            return -1;
    }
    if (n != need)
        return -1;
    return 0;
}

static void fill_legacy(MiaSong *s)
{
    int i;
    int p;
    int g;

    for (i = 0; i < MIA_CHANNELS; i++) {
        s->ch[i].nextPat = MIA_PAT_NONE;
        if (s->ch[i].instCut < 20)
            s->ch[i].instCut = 1000;
        blank_patterns(&s->ch[i]);
    }
    for (g = 0; g < MIA_GROUPS; g++)
        s->groupPoly[g] = 1;
    for (i = 0; i < MIA_SCENES; i++) {
        for (p = 0; p < MIA_CHANNELS; p++)
            s->scenePat[i][p] = (unsigned char)i;
    }
}

static int rd_fail(char *err, int errLen)
{
    file_err(err, errLen, "Could not read that file");
    return -1;
}

static int read_v11_step(const unsigned char *src, long size, long *n, MiaStep *st)
{
    unsigned int u;
    int slot;
    int cmd;

    if (!rd_u8(src, size, n, &u))
        return 0;
    st->note = (unsigned char)u;
    if (!rd_u8(src, size, n, &u))
        return 0;
    st->amp = (unsigned char)u;
    if (!rd_u8(src, size, n, &u))
        return 0;
    st->pan = (unsigned char)u;
    if (!rd_u8(src, size, n, &u))
        return 0;
    st->p4 = (unsigned char)u;
    if (!rd_u8(src, size, n, &u))
        return 0;
    st->atk = (unsigned char)u;
    if (!rd_u16(src, size, n, &u))
        return 0;
    st->sus = (unsigned short)u;
    if (!rd_u16(src, size, n, &u))
        return 0;
    st->dur = (unsigned short)u;
    if (!rd_u16(src, size, n, &u))
        return 0;
    if (u > 20000)
        u = 20000;
    st->hz = (unsigned short)u;
    for (slot = 0; slot < MIA_CMDS; slot++) {
        if (!rd_u8(src, size, n, &u))
            return 0;
        cmd = (int)u;
        if (!rd_u8(src, size, n, &u))
            return 0;
        if (cmd == MIA_CMD_PROB) {
            if (u > 100)
                u = 100;
        } else if (cmd == MIA_CMD_SWING) {
            if (u > 200)
                u = 200;
        } else if (cmd == MIA_CMD_SLIDE) {
            u = 0;
        } else if (cmd == MIA_CMD_BPM) {
            if (u < 20)
                u = 20;
            if (u > 255)
                u = 255;
        } else {
            cmd = MIA_CMD_NONE;
            u = 0;
        }
        st->cmd[slot] = (unsigned char)cmd;
        st->cmdArg[slot] = (unsigned char)u;
    }
    if (!rd_u8(src, size, n, &u))
        return 0;
    if (u > 2)
        u = 0;
    st->filt = (unsigned char)u;
    if (!rd_u16(src, size, n, &u))
        return 0;
    if (u > 20000)
        u = 20000;
    st->cut = (unsigned short)u;
    return 1;
}

static int read_v11_channels(MiaSong *s, const unsigned char *src, long size,
    long *n, unsigned long *framesOut, unsigned long *total, int version,
    char *err, int errLen)
{
    int i;
    int p;
    int r;
    int k;
    unsigned int u;
    unsigned long frames;

    for (i = 0; i < MIA_CHANNELS; i++) {
        MiaChannel *ch;
        int tune;

        ch = &s->ch[i];
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u >= MIA_INST_COUNT)
            u = 0;
        ch->instrument = (unsigned char)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        ch->divIndex = (unsigned char)clamp_div((int)u);
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        ch->mute = u ? 1 : 0;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        ch->hzMode = u ? 1 : 0;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        ch->mixVol = (unsigned char)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        ch->mixPan = (unsigned char)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        tune = (int)(signed char)u;
        if (tune < -48)
            tune = -48;
        if (tune > 48)
            tune = 48;
        ch->tune = (signed char)tune;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u > 2)
            u = 0;
        ch->instFilt = (unsigned char)u;
        if (!rd_u16(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u > 20000)
            u = 20000;
        ch->instCut = (unsigned short)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u > MIA_GROUPS)
            u = 0;
        ch->muteGroup = (unsigned char)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u > MIA_SC_SLAVE)
            u = MIA_SC_OFF;
        ch->scRole = (unsigned char)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u > MIA_GROUPS)
            u = 0;
        ch->scGroup = (unsigned char)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        ch->scDepth = (unsigned char)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u >= MIA_PATTERNS)
            u = 0;
        ch->editPat = (unsigned char)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u >= MIA_PATTERNS)
            u = 0;
        ch->playPat = (unsigned char)u;
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u >= MIA_PATTERNS)
            u = MIA_PAT_NONE;
        ch->nextPat = (unsigned char)u;
        for (k = 0; k < 32; k++) {
            if (!rd_u8(src, size, n, &u))
                return rd_fail(err, errLen);
            ch->fileName[k] = (char)u;
        }
        ch->fileName[31] = 0;
        if (!rd_u32(src, size, n, &frames))
            return rd_fail(err, errLen);
        if ((long)frames > sample_cap()) {
            file_err(err, errLen, "A sample in that file is too long");
            return -1;
        }
        ch->sampleCh = 1;
        if (version >= 21) {
            if (!rd_u8(src, size, n, &u))
                return rd_fail(err, errLen);
            if (u == 2)
                ch->sampleCh = 2;
        }
        if (*total > 2000000000UL - frames * (unsigned long)sample_span(ch->sampleCh))
            return rd_fail(err, errLen);
        *total += frames * (unsigned long)sample_span(ch->sampleCh);
        framesOut[i] = frames;
        ch->sampleFrames = frames;
        ch->sample = 0;
        for (p = 0; p < MIA_PATTERNS; p++) {
            if (!rd_u16(src, size, n, &u))
                return rd_fail(err, errLen);
            if (u < 1)
                u = 1;
            if (u > MIA_MAX_ROWS)
                u = MIA_MAX_ROWS;
            ch->pat[p].length = (unsigned short)u;
            for (r = 0; r < MIA_MAX_ROWS; r++) {
                if (!read_v11_step(src, size, n, &ch->pat[p].step[r]))
                    return rd_fail(err, errLen);
            }
        }
    }
    return 0;
}

static int read_v11_tail(MiaSong *s, const unsigned char *src, long size, long *n,
    char *err, int errLen)
{
    int i;
    int c;
    unsigned int u;

    for (i = 0; i < MIA_GROUPS; i++) {
        if (!rd_u8(src, size, n, &u))
            return rd_fail(err, errLen);
        if (u < 1)
            u = 1;
        if (u > MIA_CHANNELS)
            u = MIA_CHANNELS;
        s->groupPoly[i] = (unsigned char)u;
    }
    for (i = 0; i < MIA_SCENES; i++) {
        for (c = 0; c < MIA_CHANNELS; c++) {
            if (!rd_u8(src, size, n, &u))
                return rd_fail(err, errLen);
            if (u >= MIA_PATTERNS)
                u = 0;
            s->scenePat[i][c] = (unsigned char)u;
        }
    }
    return 0;
}

static MiaSong gParseSong;

static int read_header(MiaSong *dst, const unsigned char *src, long size,
    unsigned long *framesOut, long *pcmAt, char *err, int errLen)
{
    MiaSong *s;
    long n;
    unsigned long magic;
    unsigned int u;
    unsigned long frames;
    unsigned long total;
    unsigned int version;
    int i;
    int r;
    int k;
    int rows;
    int cmd;
    int fileCh;

    if (src == 0 || framesOut == 0 || pcmAt == 0) {
        file_err(err, errLen, "Could not read that file");
        return -1;
    }
    /* A song is about 15K. The file dialog has already used a lot of
       the stack, so the spare copy lives with the program, not here. */
    s = dst;
    if (s == 0)
        s = &gParseSong;
    memset(s, 0, sizeof(*s));
    n = 0;
    if (!rd_u32(src, size, &n, &magic) || magic != 0x4D696153UL) {
        file_err(err, errLen, "Not a MIA SEQ file");
        return -1;
    }
    if (!rd_u16(src, size, &n, &u) || u < 1 || u > 25) {
        file_err(err, errLen, "That file is from a newer MIA SEQ");
        return -1;
    }
    version = u;
    if (!rd_u8(src, size, &n, &u)) {
        file_err(err, errLen, "Could not read that file");
        return -1;
    }
    s->master = (unsigned char)u;
    if (!rd_u16(src, size, &n, &u)) {
        file_err(err, errLen, "Could not read that file");
        return -1;
    }
    if (u > 2000)
        u = 2000;
    s->slideMs = (unsigned short)u;
    if (!rd_u8(src, size, &n, &u)) {
        file_err(err, errLen, "Could not read that file");
        return -1;
    }
    s->tempo = 12000;
    if (version >= 10) {
        if (!rd_u16(src, size, &n, &u)) {
            file_err(err, errLen, "Could not read that file");
            return -1;
        }
        if (u < 2000)
            u = 2000;
        if (u > 40000)
            u = 40000;
        s->tempo = (unsigned short)u;
    }
    total = 0;
    /* Version 7 and earlier stored four channels. Version 11 stores patterns. */
    for (i = 0; i < MIA_CHANNELS; i++)
        framesOut[i] = 0;
    if (version >= 11) {
        if (read_v11_channels(s, src, size, &n, framesOut, &total, (int)version, err, errLen) != 0)
            return -1;
        fileCh = MIA_CHANNELS;
    } else {
        fileCh = (version < 8) ? 4 : MIA_CHANNELS;
    }
    for (i = 0; i < fileCh && version < 11; i++) {
        if (!rd_u8(src, size, &n, &u)) {
            file_err(err, errLen, "Could not read that file");
            return -1;
        }
        if (u >= MIA_INST_COUNT)
            u = 0;
        s->ch[i].instrument = (unsigned char)u;
        if (!rd_u8(src, size, &n, &u)) {
            file_err(err, errLen, "Could not read that file");
            return -1;
        }
        s->ch[i].divIndex = (unsigned char)clamp_div((int)u);
        if (version >= 3) {
            if (!rd_u16(src, size, &n, &u)) {
                file_err(err, errLen, "Could not read that file");
                return -1;
            }
        } else if (!rd_u8(src, size, &n, &u)) {
            file_err(err, errLen, "Could not read that file");
            return -1;
        }
        if (u < 1)
            u = 1;
        if (u > MIA_MAX_ROWS)
            u = MIA_MAX_ROWS;
        s->ch[i].pat[0].length = (unsigned short)u;
        if (!rd_u8(src, size, &n, &u)) {
            file_err(err, errLen, "Could not read that file");
            return -1;
        }
        s->ch[i].mute = u ? 1 : 0;
        s->ch[i].mixVol = 255;
        s->ch[i].mixPan = 128;
        if (version >= 2) {
            if (!rd_u8(src, size, &n, &u)) {
                file_err(err, errLen, "Could not read that file");
                return -1;
            }
            s->ch[i].hzMode = u ? 1 : 0;
        }
        if (version >= 4) {
            if (!rd_u8(src, size, &n, &u)) {
                file_err(err, errLen, "Could not read that file");
                return -1;
            }
            s->ch[i].mixVol = (unsigned char)u;
            if (!rd_u8(src, size, &n, &u)) {
                file_err(err, errLen, "Could not read that file");
                return -1;
            }
            s->ch[i].mixPan = (unsigned char)u;
        }
        for (k = 0; k < 32; k++) {
            if (!rd_u8(src, size, &n, &u)) {
                file_err(err, errLen, "Could not read that file");
                return -1;
            }
            s->ch[i].fileName[k] = (char)u;
        }
        s->ch[i].fileName[31] = 0;
        if (!rd_u32(src, size, &n, &frames)) {
            file_err(err, errLen, "Could not read that file");
            return -1;
        }
        if ((long)frames > sample_cap()) {
            file_err(err, errLen, "A sample in that file is too long");
            return -1;
        }
        if (total > 2000000000UL - frames)
            return -1;
        total += frames;
        framesOut[i] = frames;
        s->ch[i].sampleFrames = frames;
        s->ch[i].sampleCh = 1;
        s->ch[i].sample = 0;
        rows = (version >= 3) ? MIA_MAX_ROWS : 64;
        for (r = 0; r < rows; r++) {
            MiaStep *st;

            st = &s->ch[i].pat[0].step[r];
            if (!rd_u8(src, size, &n, &u)) {
                file_err(err, errLen, "Could not read that file");
                return -1;
            }
            st->note = (unsigned char)u;
            if (!rd_u8(src, size, &n, &u))
                return -1;
            st->amp = (unsigned char)u;
            if (!rd_u8(src, size, &n, &u))
                return -1;
            st->pan = (unsigned char)u;
            if (!rd_u8(src, size, &n, &u))
                return -1;
            st->p4 = (unsigned char)u;
            if (!rd_u8(src, size, &n, &u))
                return -1;
            st->atk = (unsigned char)u;
            if (version >= 4) {
                if (!rd_u16(src, size, &n, &u))
                    return -1;
                st->sus = (unsigned short)u;
                if (!rd_u16(src, size, &n, &u))
                    return -1;
                st->dur = (unsigned short)u;
            } else {
                if (!rd_u8(src, size, &n, &u))
                    return -1;
                st->sus = old_gate_code(u);
                if (!rd_u8(src, size, &n, &u))
                    return -1;
                st->dur = old_gate_code(u);
                if (st->dur != MIA_GATE_HOLD && st->dur > MIA_DUR_MAX_MS)
                    st->dur = MIA_DUR_MAX_MS;
            }
            if (version >= 2) {
                if (!rd_u16(src, size, &n, &u))
                    return -1;
                if (u > 20000)
                    u = 20000;
                st->hz = (unsigned short)u;
                if (!rd_u8(src, size, &n, &u))
                    return -1;
                cmd = (int)u;
                if (!rd_u8(src, size, &n, &u))
                    return -1;
                if (cmd == MIA_CMD_PROB) {
                    if (u > 100)
                        u = 100;
                    st->cmd[0] = MIA_CMD_PROB;
                } else if (cmd == MIA_CMD_SWING) {
                    if (u > 200)
                        u = 200;
                    st->cmd[0] = MIA_CMD_SWING;
                } else if (cmd == MIA_CMD_SLIDE) {
                    st->cmd[0] = MIA_CMD_SLIDE;
                    u = 0;
                } else {
                    u = 0;
                    st->cmd[0] = MIA_CMD_NONE;
                }
                st->cmdArg[0] = (unsigned char)u;
            }
            if (version >= 9) {
                if (!rd_u8(src, size, &n, &u))
                    return -1;
                if (u > 2)
                    u = 0;
                st->filt = (unsigned char)u;
                if (!rd_u16(src, size, &n, &u))
                    return -1;
                if (u > 20000)
                    u = 20000;
                st->cut = (unsigned short)u;
            }
        }
    }
    for (i = fileCh; i < MIA_CHANNELS; i++) {
        s->ch[i].pat[0].length = 16;
        s->ch[i].divIndex = MIA_DIV_4_1;
        s->ch[i].instrument = (unsigned char)(i % 4);
        s->ch[i].mixVol = 255;
        s->ch[i].mixPan = 128;
        s->ch[i].nextPat = MIA_PAT_NONE;
        s->ch[i].instCut = 1000;
        blank_patterns(&s->ch[i]);
    }
    {
        int fileLfos;
        MiaLfo skip;

        /* Version 4 and earlier stored 16. Version 5 stored 4.
           Version 6 stores one record per LFO in this build. */
        if (version < 5)
            fileLfos = 16;
        else if (version < 6)
            fileLfos = 4;
        else
            fileLfos = MIA_LFOS;
        for (i = 0; i < fileLfos; i++) {
        MiaLfo *lfo;

        lfo = (i < MIA_LFOS) ? &s->lfo[i] : &skip;
        if (!rd_u8(src, size, &n, &u))
            return -1;
        lfo->shape = (unsigned char)(u & 3u);
        if (!rd_u8(src, size, &n, &u))
            return -1;
        lfo->mode = (unsigned char)(u ? MIA_LFO_BAR : MIA_LFO_MS);
        if (!rd_u8(src, size, &n, &u))
            return -1;
        if (u >= MIA_DEST_COUNT)
            u = 0;
        lfo->dest = (unsigned char)u;
        if (!rd_u8(src, size, &n, &u))
            return -1;
        lfo->depth = (unsigned char)u;
        if (!rd_u8(src, size, &n, &u))
            return -1;
        if (version < 6) {
            if (u >= 4)
                u = 0;
        } else if (version < 8) {
            /* Those files counted channels as 0..3 and LFO 1 as 4. */
            if (u >= 18)
                u = 0;
            else if (u >= 4)
                u += 4;
        } else if (u >= (unsigned int)(MIA_CHANNELS + MIA_LFOS)) {
            u = 0;
        }
        if (i < MIA_LFOS && u == (unsigned int)(MIA_CHANNELS + i))
            u = 0;
        lfo->track = (unsigned char)u;
        if (lfo->track >= MIA_CHANNELS && lfo->dest > 2)
            lfo->dest = 0;
        if (!rd_u16(src, size, &n, &u))
            return -1;
        if (u < 10)
            u = 10;
        if (u > MIA_LFO_MAX_MS)
            u = MIA_LFO_MAX_MS;
        lfo->ms = (unsigned short)u;
        if (!rd_u16(src, size, &n, &u))
            return -1;
        if (version < 7)
            u *= 16;
        if (u < 1)
            u = 1;
        if (u > 1024)
            u = 1024;
        lfo->barsQ = (unsigned short)u;
        }
    }
    if (version < 9) {
        for (i = 0; i < MIA_ENVS; i++)
            init_env(&s->env[i], i);
    } else {
        for (i = 0; i < MIA_ENVS; i++) {
            MiaEnv *env;

            env = &s->env[i];
            if (!rd_u8(src, size, &n, &u))
                return -1;
            if (u >= MIA_CHANNELS)
                u = 0;
            env->track = (unsigned char)u;
            if (!rd_u8(src, size, &n, &u))
                return -1;
            if (u > MIA_DEST_LFO_RATE)
                u = MIA_DEST_VOL;
            env->dest = (unsigned char)u;
            if (!rd_u8(src, size, &n, &u))
                return -1;
            env->depth = (unsigned char)u;
            if (!rd_u16(src, size, &n, &u))
                return -1;
            if (u > 4000)
                u = 4000;
            env->atkMs = (unsigned short)u;
            env->decMs = 0;
            env->susLvl = 255;
            if (version >= 14) {
                if (!rd_u16(src, size, &n, &u))
                    return -1;
                env->decMs = (unsigned short)(u > 4000 ? 4000 : u);
                if (!rd_u8(src, size, &n, &u))
                    return -1;
                env->susLvl = (unsigned char)u;
            }
            if (!rd_u16(src, size, &n, &u))
                return -1;
            if (u == MIA_GATE_HOLD)
                u = 0;
            if (u > 30000)
                u = 30000;
            env->relMs = (unsigned short)u;
        }
    }
    if (version >= 11) {
        if (read_v11_tail(s, src, size, &n, err, errLen) != 0)
            return -1;
    } else {
        fill_legacy(s);
    }
    for (i = 0; i < MIA_CHANNELS; i++) {
        if (s->ch[i].voices < 1)
            s->ch[i].voices = 1;
        if (s->ch[i].adsrA == 0 && s->ch[i].adsrD == 0 && s->ch[i].adsrR == 0
                && s->ch[i].adsrS == 0)
            s->ch[i].adsrS = 255;
    }
    for (i = 0; i < MIA_KITS; i++) {
        if (s->kit[0][i].voices < 1)
            s->kit[0][i].voices = MIA_POLY;
        if (s->kit[0][i].adsrS == 0)
            s->kit[0][i].adsrS = 255;
    }
    if (n > 2000000000L - (long)total * 2L) {
        file_err(err, errLen, "Could not read that file");
        return -1;
    }
    /* Trailing bytes are ignored. A strict equal check rejected files
       that were a project plus a little padding. */
    if (size < n + (long)total * 2L) {
        file_err(err, errLen, "That file is incomplete");
        return -1;
    }
    *pcmAt = n;
    adopt_track_kits(s);
    return 0;
}

int mia_song_sample_frames(const unsigned char *src, long size,
    unsigned long *framesOut, unsigned char *chansOut, char *err, int errLen)
{
    long pcm;
    int i;
    unsigned long frames[MIA_CHANNELS];

    if (read_header(0, src, size, frames, &pcm, err, errLen) != 0)
        return -1;
    for (i = 0; i < MIA_CHANNELS; i++) {
        framesOut[i] = frames[i];
        if (chansOut != 0)
            chansOut[i] = (unsigned char)sample_span(gParseSong.ch[i].sampleCh);
    }
    return 0;
}

int mia_song_import(MiaSong *dst, const unsigned char *src, long size,
    short **samples, char *err, int errLen)
{
    unsigned long frames[MIA_CHANNELS];
    long pcm;
    long at;
    int i;
    unsigned long k;

    if (dst == 0) {
        file_err(err, errLen, "Could not read that file");
        return -1;
    }
    if (read_header(dst, src, size, frames, &pcm, err, errLen) != 0)
        return -1;
    at = pcm;
    for (i = 0; i < MIA_CHANNELS; i++) {
        dst->ch[i].sample = 0;
        dst->ch[i].sampleFrames = frames[i];
        if (frames[i] == 0)
            continue;
        if (samples == 0 || samples[i] == 0) {
            file_err(err, errLen, "Not enough memory");
            return -1;
        }
        for (k = 0; k < frames[i] * (unsigned long)sample_span(dst->ch[i].sampleCh); k++) {
            unsigned int u;
            int s16;

            if (!rd_u16(src, size, &at, &u)) {
                file_err(err, errLen, "That file is incomplete");
                return -1;
            }
            s16 = (int)u;
            if (s16 >= 32768)
                s16 -= 65536;
            samples[i][k] = (short)s16;
        }
        dst->ch[i].sample = samples[i];
    }
    if (size >= 6 && ((src[4] << 8) | src[5]) >= 12) {
        unsigned int u;
        unsigned long kitFrames[MIA_KITS];
        int p;
        int r;
        int ki;
        int fileVer;

        fileVer = (src[4] << 8) | src[5];

        for (ki = 0; ki < MIA_KITS; ki++)
            kitFrames[ki] = 0;

        if (!rd_u8(src, size, &at, &u))
            return -1;
        if (u >= MIA_SCENES)
            u = 0;
        dst->curScene = (unsigned char)u;
        for (i = 0; i < MIA_CHANNELS; i++) {
            MiaChannel *ch;

            ch = &dst->ch[i];
            if (!rd_u8(src, size, &at, &u))
                return -1;
            if (u < 1)
                u = 1;
            if (u > MIA_POLY)
                u = MIA_POLY;
            ch->voices = (unsigned char)u;
            if (!rd_u16(src, size, &at, &u))
                return -1;
            ch->adsrA = (unsigned short)(u > 4000 ? 4000 : u);
            if (!rd_u16(src, size, &at, &u))
                return -1;
            ch->adsrD = (unsigned short)(u > 4000 ? 4000 : u);
            if (!rd_u8(src, size, &at, &u))
                return -1;
            ch->adsrS = (unsigned char)u;
            if (!rd_u16(src, size, &at, &u))
                return -1;
            ch->adsrR = (unsigned short)(u > MIA_REL_MAX_MS ? MIA_REL_MAX_MS : u);
            if (!rd_u8(src, size, &at, &u))
                return -1;
            if (u >= MIA_CHAIN)
                u = 0;
            ch->chainRow = (unsigned char)u;
            if (!rd_u8(src, size, &at, &u))
                return -1;
            ch->chainLeft = (unsigned char)u;
            for (ki = 0; ki < MIA_CHAIN; ki++) {
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                ch->chain[ki].pat = (unsigned char)(u >= MIA_PATTERNS ? 0 : u);
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                ch->chain[ki].times = (unsigned char)u;
            }
            for (p = 0; p < MIA_PATTERNS; p++) {
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                if (u > MIA_KITS)
                    u = 0;
                ch->pat[p].kit = (unsigned char)u;
            }
            for (p = 0; p < MIA_PATTERNS; p++) {
                for (r = 0; r < MIA_MAX_ROWS; r++) {
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    ch->pat[p].step[r].chord[0] = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    ch->pat[p].step[r].chord[1] = (unsigned char)u;
                }
            }
        }
        for (ki = 0; ki < MIA_KITS; ki++) {
            MiaKit *kit;
            int tune;
            unsigned long frames;

            kit = &dst->kit[0][ki];
            if (!rd_u8(src, size, &at, &u))
                return -1;
            kit->used = u ? 1 : 0;
            if (!rd_u8(src, size, &at, &u))
                return -1;
            if (u >= MIA_INST_COUNT)
                u = 0;
            kit->instrument = (unsigned char)u;
            if (!rd_u8(src, size, &at, &u))
                return -1;
            tune = (int)(signed char)u;
            if (tune < -48)
                tune = -48;
            if (tune > 48)
                tune = 48;
            kit->tune = (signed char)tune;
            if (!rd_u8(src, size, &at, &u))
                return -1;
            if (u > 2)
                u = 0;
            kit->filt = (unsigned char)u;
            if (!rd_u16(src, size, &at, &u))
                return -1;
            kit->cut = (unsigned short)(u > 20000 ? 20000 : u);
            if (!rd_u8(src, size, &at, &u))
                return -1;
            if (u < 1)
                u = 1;
            if (u > MIA_POLY)
                u = MIA_POLY;
            kit->voices = (unsigned char)u;
            if (!rd_u16(src, size, &at, &u))
                return -1;
            kit->adsrA = (unsigned short)(u > 4000 ? 4000 : u);
            if (!rd_u16(src, size, &at, &u))
                return -1;
            kit->adsrD = (unsigned short)(u > 4000 ? 4000 : u);
            if (!rd_u8(src, size, &at, &u))
                return -1;
            kit->adsrS = (unsigned char)u;
            if (!rd_u16(src, size, &at, &u))
                return -1;
            kit->adsrR = (unsigned short)(u > MIA_REL_MAX_MS ? MIA_REL_MAX_MS : u);
            for (k = 0; k < 32; k++) {
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                kit->fileName[k] = (char)u;
            }
            kit->fileName[31] = 0;
            if (!rd_u32(src, size, &at, &frames))
                return -1;
            if ((long)frames > sample_cap())
                return -1;
            kit->sampleCh = 1;
            if (fileVer >= 21) {
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                if (u == 2)
                    kit->sampleCh = 2;
            }
            kit->sampleFrames = frames;
            kit->sample = 0;
            kitFrames[ki] = frames * (unsigned long)sample_span(kit->sampleCh);
        }
        /* Samples follow every kit header, then the LFO block. Reading
           a sample inside the header loop pulls the next kit's header
           in as audio and the file will not open. */
        for (ki = 0; ki < MIA_KITS; ki++) {
            MiaKit *kit;

            kit = &dst->kit[0][ki];
            if (kitFrames[ki] == 0)
                continue;
            kit->sample = (short *)malloc(kitFrames[ki] * sizeof(short));
            if (kit->sample == 0) {
                file_err(err, errLen, "Not enough memory");
                return -1;
            }
            for (k = 0; k < kitFrames[ki]; k++) {
                int s16;

                if (!rd_u16(src, size, &at, &u)) {
                    file_err(err, errLen, "That file is incomplete");
                    return -1;
                }
                s16 = (int)u;
                if (s16 >= 32768)
                    s16 -= 65536;
                ((short *)kit->sample)[k] = (short)s16;
            }
        }
    }
    if (((src[4] << 8) | src[5]) >= 13) {
        unsigned int u;

        for (i = 0; i < MIA_KITS; i++) {
            int li;

            for (li = 0; li < MIA_KIT_LFOS; li++) {
                MiaLfo *lfo;

                lfo = &dst->kit[0][i].lfo[li];
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                lfo->shape = (unsigned char)(u & 3u);
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                lfo->mode = u ? MIA_LFO_BAR : MIA_LFO_MS;
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                if (u > MIA_DEST_LFO)
                    u = 0;
                lfo->dest = (unsigned char)u;
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                lfo->depth = (unsigned char)u;
                if (!rd_u8(src, size, &at, &u))
                    return -1;
                lfo->track = (unsigned char)u;
                if (!rd_u16(src, size, &at, &u))
                    return -1;
                lfo->ms = (unsigned short)u;
                if (!rd_u16(src, size, &at, &u))
                    return -1;
                lfo->barsQ = (unsigned short)u;
            }
            {
                int envN;
                int ei;

                envN = (((src[4] << 8) | src[5]) >= 14) ? MIA_KIT_ENVS : 2;
                for (ei = 0; ei < envN; ei++) {
                    MiaEnv *env;

                    env = &dst->kit[0][i].env[ei];
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    env->track = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    if (u > MIA_DEST_LFO_RATE)
                        u = 0;
                    env->dest = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    env->depth = (unsigned char)u;
                    if (!rd_u16(src, size, &at, &u))
                        return -1;
                    env->atkMs = (unsigned short)(u > 4000 ? 4000 : u);
                    env->decMs = 0;
                    env->susLvl = 255;
                    if (((src[4] << 8) | src[5]) >= 14) {
                        if (!rd_u16(src, size, &at, &u))
                            return -1;
                        env->decMs = (unsigned short)(u > 4000 ? 4000 : u);
                        if (!rd_u8(src, size, &at, &u))
                            return -1;
                        env->susLvl = (unsigned char)u;
                    }
                    if (!rd_u16(src, size, &at, &u))
                        return -1;
                    if (u == MIA_GATE_HOLD)
                        u = 0;
                    env->relMs = (unsigned short)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    if (u >= MIA_KIT_LFOS)
                        u = 0;
                    dst->kit[0][i].envLfo[ei] = (unsigned char)u;
                }
            }
            if (((src[4] << 8) | src[5]) >= 15) {
                if (!rd_u16(src, size, &at, &u))
                    return -1;
                dst->kit[0][i].wtIndex = (unsigned short)u;
                if (((src[4] << 8) | src[5]) >= 18) {
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].choDelay = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].choDepth = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].choSpeed = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].choMix = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].choFb = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].choWidth = (unsigned char)u;
                } else {
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].choSpeed = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].choDepth = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    if (((src[4] << 8) | src[5]) >= 16) {
                        if (!rd_u8(src, size, &at, &u))
                            return -1;
                    }
                    dst->kit[0][i].choDelay = 96;
                    dst->kit[0][i].choMix = 128;
                    dst->kit[0][i].choFb = 32;
                    dst->kit[0][i].choWidth = 210;
                }
                if (((src[4] << 8) | src[5]) >= 19) {
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    if (u < 1 || u > 127)
                        u = 60;
                    dst->kit[0][i].wavRoot = (unsigned char)u;
                    if (!rd_u16(src, size, &at, &u))
                        return -1;
                    if (u > 10000)
                        u = 10000;
                    dst->kit[0][i].wavLoopLo = (unsigned short)u;
                    if (!rd_u16(src, size, &at, &u))
                        return -1;
                    if (u > 10000)
                        u = 10000;
                    dst->kit[0][i].wavLoopHi = (unsigned short)u;
                    if (!rd_u16(src, size, &at, &u))
                        return -1;
                    if (u > 1000)
                        u = 1000;
                    dst->kit[0][i].wavFade = (unsigned short)u;
                }
                if (((src[4] << 8) | src[5]) >= 20) {
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].choOn = u ? 1 : 0;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].dlyOn = u ? 1 : 0;
                    if (!rd_u16(src, size, &at, &u))
                        return -1;
                    if (u < 2)
                        u = 2;
                    if (u > 1000)
                        u = 1000;
                    dst->kit[0][i].dlyMs = (unsigned short)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].dlyFb = (unsigned char)u;
                    if (!rd_u8(src, size, &at, &u))
                        return -1;
                    dst->kit[0][i].dlyMix = (unsigned char)u;
                }
            }
        }
    }
    if (size >= 6 && ((src[4] << 8) | src[5]) < 15) {
        for (i = 0; i < MIA_KITS; i++) {
            dst->kit[0][i].wtIndex = 0;
            dst->kit[0][i].choDelay = 96;
            dst->kit[0][i].choDepth = 150;
            dst->kit[0][i].choSpeed = 64;
            dst->kit[0][i].choMix = 128;
            dst->kit[0][i].choFb = 32;
            dst->kit[0][i].choWidth = 210;
        }
    }
    if (size >= 6 && ((src[4] << 8) | src[5]) < 19) {
        for (i = 0; i < MIA_KITS; i++)
            dst->kit[0][i].wavRoot = 60;
    }
    if (size >= 6 && ((src[4] << 8) | src[5]) < 20) {
        for (i = 0; i < MIA_KITS; i++) {
            dst->kit[0][i].choOn = dst->kit[0][i].instrument == MIA_TABLE ? 1 : 0;
            dst->kit[0][i].dlyOn = 0;
            dst->kit[0][i].dlyMs = 250;
            dst->kit[0][i].dlyFb = 80;
            dst->kit[0][i].dlyMix = 128;
        }
    }
    if (size >= 6 && ((src[4] << 8) | src[5]) >= 17) {
        if (!rd_zstr(src, size, &at, dst->exportDir, MIA_KEEP_DIR)
                || !rd_zstr(src, size, &at, dst->exportName, MIA_KEEP_FILE)
                || !rd_zstr(src, size, &at, dst->projectDir, MIA_KEEP_DIR)
                || !rd_zstr(src, size, &at, dst->projectName, MIA_KEEP_PROJ)) {
            file_err(err, errLen, "Could not read that file");
            return -1;
        }
    }
    if (size >= 6 && ((src[4] << 8) | src[5]) >= 22) {
        int zi;

        if (!rd_zstr(src, size, &at, dst->sampleDir, MIA_KEEP_DIR)) {
            file_err(err, errLen, "Could not read that file");
            return -1;
        }
        for (i = 0; i < MIA_CHANNELS; i++) {
            for (zi = 0; zi < MIA_ZONES; zi++) {
                if (!rd_zone(src, size, &at, &dst->ch[i].zone[zi], err, errLen)) {
                    if (err != 0 && err[0] == 0)
                        file_err(err, errLen, "Could not read that file");
                    return -1;
                }
            }
        }
        for (i = 0; i < MIA_KITS; i++) {
            for (zi = 0; zi < MIA_ZONES; zi++) {
                if (!rd_zone(src, size, &at, &dst->kit[0][i].zone[zi], err, errLen)) {
                    if (err != 0 && err[0] == 0)
                        file_err(err, errLen, "Could not read that file");
                    return -1;
                }
            }
        }
    }
    if (size >= 6 && ((src[4] << 8) | src[5]) >= 23) {
        int si;
        int ci;
        unsigned int flag;
        int sc;

        for (si = 0; si < MIA_SCENES; si++) {
            for (ci = 0; ci < MIA_CHANNELS; ci++) {
                if (!rd_u8(src, size, &at, &flag))
                    return -1;
                dst->sceneMute[si][ci] = flag ? 1 : 0;
            }
        }
        for (si = 0; si < MIA_SCENES; si++) {
            for (ci = 0; ci < MIA_CHANNELS; ci++) {
                if (!rd_u8(src, size, &at, &flag))
                    return -1;
                dst->sceneSolo[si][ci] = flag ? 1 : 0;
            }
        }
        sc = (int)dst->curScene;
        if (sc < 0 || sc >= MIA_SCENES)
            sc = 0;
        for (ci = 0; ci < MIA_CHANNELS; ci++) {
            dst->ch[ci].mute = dst->sceneMute[sc][ci];
            dst->ch[ci].solo = dst->sceneSolo[sc][ci];
        }
    } else {
        int si;
        int ci;

        for (si = 0; si < MIA_SCENES; si++) {
            for (ci = 0; ci < MIA_CHANNELS; ci++)
                dst->sceneMute[si][ci] = dst->ch[ci].mute ? 1 : 0;
        }
    }
    if (size >= 6 && ((src[4] << 8) | src[5]) >= 24) {
        if (!rd_later_scenes(dst, src, size, &at, err, errLen)) {
            if (err != 0 && err[0] == 0)
                file_err(err, errLen, "Could not read that file");
            return -1;
        }
    } else
        clone_scene_kits(dst);
    if (size >= 6 && ((src[4] << 8) | src[5]) >= 25) {
        int si;
        unsigned int t;
        int sc;

        for (si = 0; si < MIA_SCENES; si++) {
            if (!rd_u16(src, size, &at, &t))
                return -1;
            if (t < 2000u)
                t = 2000u;
            if (t > 40000u)
                t = 40000u;
            dst->sceneTempo[si] = (unsigned short)t;
        }
        sc = (int)dst->curScene;
        if (sc < 0 || sc >= MIA_SCENES)
            sc = 0;
        dst->tempo = dst->sceneTempo[sc];
    } else {
        int si;
        unsigned int t;

        t = dst->tempo;
        if (t < 2000u)
            t = 2000u;
        if (t > 40000u)
            t = 40000u;
        for (si = 0; si < MIA_SCENES; si++)
            dst->sceneTempo[si] = (unsigned short)t;
        dst->tempo = (unsigned short)t;
    }
    adopt_track_kits(dst);
    return 0;
}
