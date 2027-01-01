#import <AppKit/AppKit.h>

namespace fjord
{
// JUCE's macOS peer exposes an NSView. A covered window is still "showing"
// in JUCE, so use AppKit's occlusion flag on the message thread.
bool windowIsOccluded (void* nativeView)
{
    NSWindow* window = [(__bridge NSView*) nativeView window];
    return window != nil && (window.occlusionState & NSWindowOcclusionStateVisible) == 0;
}
}
