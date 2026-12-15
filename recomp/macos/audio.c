/* AudioQueue accepts the runtime's 20 ms, 48 kHz stereo blocks unchanged.
 * The producer never waits for the device. Only the completion callback
 * hands buffers back to it. */
#include "plat.h"
#include <AudioToolbox/AudioToolbox.h>
#include <stdatomic.h>

enum { COUNT = 5, BYTES = 960 * 2 * sizeof(s16) };
static AudioQueueRef device;
static AudioQueueBufferRef slots[COUNT];
static atomic_bool busy[COUNT];
static unsigned primed;
#ifdef ROR_MAC_PROFILE
#include "profile.h"
static atomic_uint outstanding;
#endif

static void finished(void *ctx, AudioQueueRef queue, AudioQueueBufferRef buffer) {
    for (int i = 0; i < COUNT; ++i)
        if (buffer == slots[i]) {
#ifdef ROR_MAC_PROFILE
            unsigned left = atomic_fetch_sub(&outstanding, 1) - 1;
            mp_event("return", i, left, 0, 0);
#endif
            atomic_store(&busy[i], 0);
        }
}

void adev_close(void) {
    if (!device) return;
    AudioQueueStop(device, true);
    AudioQueueDispose(device, true);
    device = NULL;
    primed = 0;
#ifdef ROR_MAC_PROFILE
    atomic_store(&outstanding, 0);
#endif
    for (int i = 0; i < COUNT; ++i) {
        slots[i] = NULL;
        atomic_store(&busy[i], 0);
    }
}

void adev_open(void) {
    if (device) return;
    AudioStreamBasicDescription fmt = {
        .mSampleRate = 48000, .mFormatID = kAudioFormatLinearPCM,
        .mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
        .mBytesPerPacket = 4, .mFramesPerPacket = 1, .mBytesPerFrame = 4,
        .mChannelsPerFrame = 2, .mBitsPerChannel = 16
    };
    OSStatus err = AudioQueueNewOutput(&fmt, finished, NULL, NULL, NULL, 0, &device);
    for (int i = 0; !err && i < COUNT; ++i)
        err = AudioQueueAllocateBuffer(device, BYTES, &slots[i]);
    if (err) {
        fprintf(stderr, "[audio] cannot open macOS audio queue (%d)\n", (int)err);
        adev_close();
    }
}

void adev_play(const s16 *pcm) {
    if (!device) return;
    for (int i = 0; i < COUNT; ++i) {
        if (atomic_exchange(&busy[i], 1)) continue;
        AudioQueueBufferRef buf = slots[i];
        memcpy(buf->mAudioData, pcm, BYTES);
        buf->mAudioDataByteSize = BYTES;
#ifdef ROR_MAC_PROFILE
        unsigned depth = atomic_fetch_add(&outstanding, 1) + 1;
        mp_event("enqueue", i, depth, 0, 0);
#endif
        OSStatus err = AudioQueueEnqueueBuffer(device, buf, 0, NULL);
        if (!err && primed < 3 && ++primed == 3) {
            err = AudioQueueStart(device, NULL);
            if (!err) fprintf(stderr, "[audio] macOS AudioQueue started (48 kHz stereo)\n");
        }
        if (err) {
            fprintf(stderr, "[audio] macOS queue stopped (%d)\n", (int)err);
            adev_close();
        }
        return;
    }
#ifdef ROR_MAC_PROFILE
    mp_event("full", COUNT, 0, 0, 0);
#endif
}
