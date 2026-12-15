/* GameController reports the same physical layout for Xbox and Sony pads.
 * Dead zones, legend overrides and conversion to guest input stay in pad.c. */
#import <GameController/GameController.h>
#include "plat.h"

static int selection, sony;
static BOOL playstation(GCController *c) {
    return [c.extendedGamepad isKindOfClass:GCDualShockGamepad.class] ||
           [c.extendedGamepad isKindOfClass:GCDualSenseGamepad.class];
}

void hpad_select(int which) { selection = which; }
const char *hpad_status(void) { return "macOS GameController"; }
const char *hpad_kind(void) { return sony ? "playstation" : "xbox"; }
/* Motor support uses a separate asynchronous Core Haptics engine on macOS. */
void hpad_rumble(int small, int big) { (void)small; (void)big; }

static s16 axis(float x) { return (s16)lrintf(fmaxf(-1, fminf(1, x)) * 32767); }

int hpad_poll(HostPad *st, char *name, size_t n) {
    @autoreleasepool {
        for (GCController *c in GCController.controllers) {
            GCExtendedGamepad *g = c.extendedGamepad;
            if (!g || (selection && selection != (playstation(c) ? 2 : 1))) continue;
            sony = playstation(c);
            snprintf(name, n, "%s", (c.vendorName ?: @"Gamepad").UTF8String);
            *st = (HostPad){
                .lx = axis(g.leftThumbstick.xAxis.value), .ly = axis(g.leftThumbstick.yAxis.value),
                .rx = axis(g.rightThumbstick.xAxis.value), .ry = axis(g.rightThumbstick.yAxis.value),
                .lt = (u8)lrintf(g.leftTrigger.value * 255), .rt = (u8)lrintf(g.rightTrigger.value * 255)
            };
#define BUTTON(key, bit) if (g.key.isPressed) st->buttons |= HPAD_##bit
            BUTTON(dpad.up, UP); BUTTON(dpad.down, DOWN);
            BUTTON(dpad.left, LEFT); BUTTON(dpad.right, RIGHT);
            BUTTON(buttonMenu, START); BUTTON(buttonOptions, BACK);
            BUTTON(leftThumbstickButton, LS); BUTTON(rightThumbstickButton, RS);
            BUTTON(leftShoulder, LB); BUTTON(rightShoulder, RB);
            BUTTON(buttonA, A); BUTTON(buttonB, B);
            BUTTON(buttonX, X); BUTTON(buttonY, Y);
#undef BUTTON
            return 1;
        }
    }
    return 0;
}
