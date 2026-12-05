// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#import <Cocoa/Cocoa.h>

#include "renderer/renderer_style_config.h"

/** A short message near the cursor, such as "Suggestions on". It never takes
 * the focus or a click, and hides itself after kEnglishToggleMessageSeconds.
 * It is drawn in the colours of the candidate window's focused row
 * (secondaryContainer), with the window's corner radius and opacity.
 */
@interface EnglishToggleIndicator : NSObject

/** One indicator for the whole input method process. */
+ (EnglishToggleIndicator *)sharedIndicator;

/** Shows |message| below |cursorRect| (screen coordinates, as returned by
 * attributesForCharacterIndex:lineHeightRectangle:), or above it when there is
 * no room below. A zero rectangle means the app did not report the cursor. */
- (void)showMessage:(NSString *)message
         cursorRect:(NSRect)cursorRect
               look:(const mozc::renderer::CandidateWindowLook &)look;

/** Hides the message at once. */
- (void)hide;

/** The window, for snapshots and hand checks. */
@property(readonly) NSWindow *window;

@end
