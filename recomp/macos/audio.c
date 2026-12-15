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

static void finished(void *ctx, AudioQueueRef queue, AudioQueueBufferRef buffer) {
    for (int i = 0; i < COUNT; ++i)
        if (buffer == slots[i]) atomic_store(&busy[i], 0);
}

void adev_close(void) {
    if (!device) return;
    AudioQueueStop(device, true);
    AudioQueueDispose(device, true);
    device = NULL;
    primed = 0;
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
}
