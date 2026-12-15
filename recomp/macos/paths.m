/* Keep the signed app immutable. The disc remains external and the two
 * releases get separate cards that survive rebuilding or moving the app. */
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "plat.h"

void mac_game_paths(const char **image, int window, const char *serial) {
    @autoreleasepool {
        NSFileManager *fm = NSFileManager.defaultManager;
        NSString *edition = [NSString stringWithUTF8String:serial];
        if (!plat_getenv("ROR_MC_DIR")) {
            NSError *error = nil;
            NSURL *dir = [fm URLForDirectory:NSApplicationSupportDirectory inDomain:NSUserDomainMask
                           appropriateForURL:nil create:YES error:&error];
            dir = [dir URLByAppendingPathComponent:@"Rule of Rose"];
            dir = [[dir URLByAppendingPathComponent:edition] URLByAppendingPathComponent:@"mc0"];
            if (!dir || strlen(dir.fileSystemRepresentation) > 900 ||
                ![fm createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:&error]) {
                fprintf(stderr, "Cannot open the macOS save directory (%s)\n",
                        error ? error.localizedDescription.UTF8String : "path too long");
                exit(1);
            }
            plat_setenv("ROR_MC_DIR", dir.fileSystemRepresentation);
        }
        if (*image || !window || ![NSBundle.mainBundle.bundlePath.pathExtension isEqualToString:@"app"]) return;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp activateIgnoringOtherApps:YES];
        NSOpenPanel *panel = NSOpenPanel.openPanel;
        panel.message = [NSString stringWithFormat:@"Choose your %@ disc image.", edition];
        panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"iso"],
                                      [UTType typeWithFilenameExtension:@"chd"]];
        if ([panel runModal] != NSModalResponseOK) exit(0);
        *image = strdup(panel.URL.fileSystemRepresentation);
        if (!*image) abort();
    }
}
