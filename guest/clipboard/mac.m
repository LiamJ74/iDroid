// SPDX-License-Identifier: GPL-3.0-or-later
// macOS's half of the clipboard it shares with Android (app/src/dev/idroid/panel/MacClipboard.java),
// a LaunchAgent in the user's session (fwprep's ensureMacClipboardAgent). Text only, through two
// files in ~/Library/Caches/dev.idroid.clipboard, each written whole and renamed into place and
// removed by the side that reads it, so no text stays on disk:
//   to-android  the pasteboard's text, after it changed in macOS;
//   to-mac      Android's clipboard text, which this puts on the pasteboard.
// Text a password manager marks as concealed stays in macOS. Nothing is logged.
#import <AppKit/AppKit.h>

static const NSUInteger limit = 1 << 20;

int main(void) {
  @autoreleasepool {
    NSString *dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Caches/dev.idroid.clipboard"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES
                                             attributes:@{NSFilePosixPermissions: @0700} error:nil];
    NSString *toAndroid = [dir stringByAppendingPathComponent:@"to-android"];
    NSString *toMac = [dir stringByAppendingPathComponent:@"to-mac"];
    NSPasteboard *board = NSPasteboard.generalPasteboard;
    __block NSInteger seen = board.changeCount;  // what is there at login stays in macOS

    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    // ponytail: polls twice a second; a kqueue on the directory if this ever shows in a profile.
    dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, 500 * NSEC_PER_MSEC, 100 * NSEC_PER_MSEC);
    dispatch_source_set_event_handler(timer, ^{
      @autoreleasepool {
        NSData *in = [NSData dataWithContentsOfFile:toMac];
        if (in) {
          unlink(toMac.fileSystemRepresentation);
          NSString *text = [[NSString alloc] initWithData:in encoding:NSUTF8StringEncoding];
          if (text.length) {
            [board clearContents];
            [board setString:text forType:NSPasteboardTypeString];
          }
          seen = board.changeCount;  // not sent back to Android
          return;
        }
        if (board.changeCount == seen) return;
        seen = board.changeCount;
        if ([board.types containsObject:@"org.nspasteboard.ConcealedType"]) return;
        NSData *out = [[board stringForType:NSPasteboardTypeString] dataUsingEncoding:NSUTF8StringEncoding];
        if (!out.length || out.length > limit) return;
        [out writeToFile:toAndroid atomically:YES];  // a temporary file, then a rename
      }
    });
    dispatch_resume(timer);
    dispatch_main();
  }
}
