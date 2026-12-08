/*
 * 44.1 kHz stereo through AudioQueue. The queue asks for a buffer;
 * the engine fills it. A G3 had to render ahead on the main thread.
 * This machine renders in the callback.
 */

#include "audio.h"

#include <AudioToolbox/AudioToolbox.h>
#include <mach/mach_time.h>
#include <string.h>

static AudioQueueRef gQueue = NULL;
static App *gApp = NULL;
static volatile unsigned long long gLastFill = 0;

/* 250 ms, in mach ticks. A buffer is about 23 ms, so a quiet stretch
   this long means the queue has stopped asking for sound. */
static unsigned long long stall_ticks(void)
{
    static unsigned long long ticks = 0;
    mach_timebase_info_data_t info;

    if (ticks != 0)
        return ticks;
    info.numer = 1;
    info.denom = 1;
    mach_timebase_info(&info);
    if (info.numer == 0)
        info.numer = 1;
    ticks = (250ULL * 1000000ULL * (unsigned long long)info.denom)
        / (unsigned long long)info.numer;
    if (ticks < 1)
        ticks = 1;
    return ticks;
}

static void fill_buffer(void *user, AudioQueueRef queue, AudioQueueBufferRef buf)
{
    App *app;
    int frames;

    app = (App *)user;
    gLastFill = mach_absolute_time();
    frames = 0;
    if (buf->mAudioDataBytesCapacity >= 4)
        frames = (int)(buf->mAudioDataBytesCapacity / 4);
    if (frames < 1) {
        buf->mAudioDataByteSize = 0;
        AudioQueueEnqueueBuffer(queue, buf, 0, NULL);
        return;
    }
    app_audio_fill(app, (short *)buf->mAudioData, frames);
    buf->mAudioDataByteSize = (UInt32)frames * 4;
    AudioQueueEnqueueBuffer(queue, buf, 0, NULL);
}

int audio_start(App *app)
{
    AudioStreamBasicDescription fmt;
    int i;
    OSStatus err;

    memset(&fmt, 0, sizeof fmt);
    fmt.mSampleRate = 44100.0;
    fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    fmt.mBitsPerChannel = 16;
    fmt.mChannelsPerFrame = 2;
    fmt.mFramesPerPacket = 1;
    fmt.mBytesPerFrame = 4;
    fmt.mBytesPerPacket = 4;

    gApp = app;
    err = AudioQueueNewOutput(&fmt, fill_buffer, app, NULL, NULL, 0, &gQueue);
    if (err != noErr) {
        app_set_sound_error(app, (int)err);
        gQueue = NULL;
        return 1;
    }
    for (i = 0; i < 3; i++) {
        AudioQueueBufferRef buf;

        err = AudioQueueAllocateBuffer(gQueue, 1024 * 4, &buf);
        if (err != noErr) {
            app_set_sound_error(app, (int)err);
            audio_stop();
            return 1;
        }
        fill_buffer(app, gQueue, buf);
    }
    err = AudioQueueStart(gQueue, NULL);
    if (err != noErr) {
        app_set_sound_error(app, (int)err);
        audio_stop();
        return 1;
    }
    AudioQueueSetParameter(gQueue, kAudioQueueParam_Volume, 1.0f);
    return 0;
}

void audio_stop(void)
{
    if (gQueue == NULL)
        return;
    AudioQueueStop(gQueue, true);
    AudioQueueDispose(gQueue, true);
    gQueue = NULL;
}

void audio_keepalive(void)
{
    unsigned long long now;
    unsigned long long last;
    App *app;

    if (gQueue == NULL || gApp == NULL)
        return;
    now = mach_absolute_time();
    last = gLastFill;
    if (last != 0 && now >= last && now - last < stall_ticks())
        return;
    app = gApp;
    audio_stop();
    audio_start(app);
}
