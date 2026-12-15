/* The hardware GS presents directly to the AppKit window's Metal layer.
 * The software renderer keeps its original buffer-to-texture path. */
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <stdatomic.h>
#include "plat.h"
#include "gs.h"
#ifdef ROR_MAC_PROFILE
#include "profile.h"
#endif

static NSWindow *window;
static CAMetalLayer *metal;
static id<MTLCommandQueue> queue;
static id<MTLBuffer> staging[3];
static id<MTLCommandBuffer> pending[3];
static unsigned slot;
static atomic_ulong acquired, presented, failed;
static atomic_ulong first_ns, last_ns;
static int timings;

/* Observe drawables here so the direct swapchain and software blitter use
 * the same measurement. An acquired drawable need not reach the display. */
@interface PlayerMetalLayer : CAMetalLayer
@end
@implementation PlayerMetalLayer
- (id<CAMetalDrawable>)nextDrawable {
#ifdef ROR_MAC_PROFILE
    uint64_t before = mp_now();
#endif
    id<CAMetalDrawable> drawable = [super nextDrawable];
    if (timings && drawable) {
#ifdef ROR_MAC_PROFILE
        uint64_t number = ++acquired;
        mp_event("drawable", number, mp_now() - before, 0, 0);
#else
        ++acquired;
#endif
        [drawable addPresentedHandler:^(id<MTLDrawable> d) {
            double time = d.presentedTime;
#ifdef ROR_MAC_PROFILE
            mp_event("display", number, time > 0 ? (uint64_t)(time * 1e9) : 0, 0, 0);
#endif
            if (time <= 0) return;
            unsigned long ns = (unsigned long)(time * 1e9);
            unsigned long first = atomic_load(&first_ns);
            while ((!first || first > ns) && !atomic_compare_exchange_weak(&first_ns, &first, ns)) {}
            unsigned long last = atomic_load(&last_ns);
            while (last < ns && !atomic_compare_exchange_weak(&last_ns, &last, ns)) {}
            ++presented;
        }];
    }
    return drawable;
}
@end

@interface PlayerDelegate : NSObject <NSWindowDelegate>
@end
@implementation PlayerDelegate
- (void)windowWillClose:(NSNotification *)note { exit(0); }
@end
static PlayerDelegate *delegate;

static void stats(void) {
    unsigned long count = atomic_load(&presented);
    unsigned long start = atomic_load(&first_ns), end = atomic_load(&last_ns);
    fprintf(stderr, "[metal] acquired %lu, positive display timestamps %lu, blit errors %lu\n",
            atomic_load(&acquired), count, atomic_load(&failed));
    if (count > 1 && end > start)
        fprintf(stderr, "[metal] %.2f presentations/s over %.3f s\n",
                (count - 1) * 1e9 / (end - start), (end - start) / 1e9);
}

int vwin_open(int w, int h, int fullscreen) {
    @autoreleasepool {
        if (![NSThread isMainThread]) return 0;
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        queue = [device newCommandQueue];
        if (!queue) return 0;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];
        NSScreen *screen = NSScreen.mainScreen;
        if (!screen) return 0;
        CGFloat scale = screen.backingScaleFactor;
        NSSize room = screen.visibleFrame.size;
        video_fit(&w, &h, (int)(room.width * scale), (int)((room.height - 36) * scale));
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                  NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
        window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, w / scale, h / scale)
                                             styleMask:style backing:NSBackingStoreBuffered defer:NO];
        window.title = @"Rule of Rose";
        window.releasedWhenClosed = NO;
        delegate = [PlayerDelegate new];
        window.delegate = delegate;
        metal = [PlayerMetalLayer layer];
        metal.device = device;
        metal.pixelFormat = MTLPixelFormatBGRA8Unorm;
        metal.framebufferOnly = NO; /* allow the buffer-to-texture blit */
        metal.opaque = YES;
        metal.allowsNextDrawableTimeout = YES;
        window.contentView.wantsLayer = YES;
        window.contentView.layer = metal;
        /* MoltenVK derives the surface extent from layer bounds in points
         * times contentsScale. A Retina view must agree before the first
         * swapchain is created, and after moving between displays. */
        metal.contentsScale = scale;
        metal.drawableSize = CGSizeMake(w, h);
        [window center];
        [window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        if (fullscreen) [window toggleFullScreen:nil];
        timings = getenv("ROR_METAL_TIMING") != NULL;
        if (timings) atexit(stats);
        fprintf(stderr, "[metal] %s GS, window device %s\n",
                gs_hw_active() ? "hardware" : "software", device.name.UTF8String);
        return 1;
    }
}

static u16 key_bit(unsigned key) {
    switch (key) {
    case 126: return 0x10; case 124: return 0x20; case 125: return 0x40; case 123: return 0x80;
    case 6: return 0x4000; case 7: return 0x2000; case 0: return 0x8000; case 1: return 0x1000; /* Z X A S */
    case 36: case 76: return 8; case 51: return 1; /* Return, keypad Enter, Delete */
    case 12: return 0x400; case 13: return 0x800; case 14: return 0x100; case 15: return 0x200; /* Q W E R */
    default: return 0;
    }
}

void vwin_pump(u16 *buttons) {
    @autoreleasepool {
        NSEvent *e;
        while ((e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil
                                          inMode:NSDefaultRunLoopMode dequeue:YES])) {
            if (e.type == NSEventTypeKeyDown || e.type == NSEventTypeKeyUp) {
                BOOL down = e.type == NSEventTypeKeyDown;
                if (down && (e.keyCode == 53 || (e.keyCode == 12 && (e.modifierFlags & NSEventModifierFlagCommand))))
                    exit(0);
                if (e.keyCode == 103 || (e.keyCode == 36 && (e.modifierFlags & NSEventModifierFlagOption))) {
                    if (down && !e.isARepeat) [window toggleFullScreen:nil];
                    continue;
                }
                u16 bit = key_bit(e.keyCode);
                if (bit) {
                    if (down) *buttons &= (u16)~bit;
                    else *buttons |= bit;
                    continue;
                }
            }
            [NSApp sendEvent:e];
        }
        if (!window.isKeyWindow) *buttons = 0xffff;
        [NSApp updateWindows];
    }
}
void vwin_size(int *w, int *h) {
    @autoreleasepool {
        NSView *view = window.contentView;
        CGFloat scale = window.backingScaleFactor;
        if (scale > 0 && metal.contentsScale != scale) metal.contentsScale = scale;
        NSSize size = [view convertRectToBacking:view.bounds].size;
        *w = (int)size.width;
        *h = (int)size.height;
        if (*w > 0 && *h > 0) {
            CGSize pixels = CGSizeMake(*w, *h);
            if (!CGSizeEqualToSize(metal.drawableSize, pixels)) metal.drawableSize = pixels;
        }
    }
}

void vwin_show(const u32 *px, int w, int h) {
    @autoreleasepool {
        if (w <= 0 || h <= 0 || window.isMiniaturized) return;
        id<CAMetalDrawable> drawable = [metal nextDrawable];
        if (!drawable || drawable.texture.width != (NSUInteger)w || drawable.texture.height != (NSUInteger)h)
            return;
        const NSUInteger row = ((NSUInteger)w * 4 + 255) & ~(NSUInteger)255;
        const NSUInteger bytes = row * h;
        [pending[slot] waitUntilCompleted];
        if (staging[slot].length < bytes)
            staging[slot] = [metal.device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
        id<MTLBuffer> buf = staging[slot];
        if (!buf) { ++failed; return; }
        for (int y = 0; y < h; ++y) {
            u32 *dst = (u32 *)((u8 *)buf.contents + row * y);
            const u32 *src = px + (size_t)y * w;
            for (int x = 0; x < w; ++x) dst[x] = src[x] | 0xff000000u;
        }
        id<MTLCommandBuffer> cmd = [queue commandBuffer];
        id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
        if (!blit) { ++failed; return; }
        [blit copyFromBuffer:buf sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:bytes
                  sourceSize:MTLSizeMake(w,h,1) toTexture:drawable.texture destinationSlice:0
            destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
        [blit endEncoding];
#ifdef ROR_MAC_PROFILE
        uint64_t number = atomic_load(&acquired);
        if (mp_field() && getenv("ROR_MAC_HASH"))
            mp_event("pixels", number, mp_hash(px, (size_t)w * h * 4), w, h);
#endif
        [cmd addCompletedHandler:^(id<MTLCommandBuffer> done) {
#ifdef ROR_MAC_PROFILE
            if (done.GPUEndTime > done.GPUStartTime && done.GPUStartTime > 0)
                mp_event("blit", number, (uint64_t)((done.GPUEndTime - done.GPUStartTime) * 1e9), 0, 0);
#endif
            if (done.status == MTLCommandBufferStatusError) {
                ++failed;
                fprintf(stderr, "[metal] %s\n", done.error.localizedDescription.UTF8String);
            }
        }];
        [cmd presentDrawable:drawable];
        [cmd commit];
        pending[slot] = cmd;
        slot = (slot + 1) % 3;
    }
}
void vwin_flush(void) {}
void vwin_native(void **a, void **b) {
    *a = (__bridge void *)metal;
    *b = NULL;
}
int vwin_refresh_hz(void) {
    @autoreleasepool {
        NSInteger hz = window.screen.maximumFramesPerSecond;
        return hz > 0 ? (int)hz : 60;
    }
}
