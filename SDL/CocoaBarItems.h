//
//  CocoaBarItems.h
//  PPSSPP
//
//  Created by Serena on 06/02/2023.
//

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void initializeOSXExtras();
/* korys: the Dock and the menu bar stay away until the mouse goes to the edge of the screen (for the window that
 * covers the screen when jungleLauncher opened the app) */
void OSXHideBars();
/* korys: the strip at the top of a MacBook's screen that the camera notch cuts into, in points (0 without one) */
int OSXTopStrip();
/* korys: true while a controller's two small middle buttons are both held (a second of that puts the game away:
 * Korys::LeaveTick) */
bool OSXComboHeld();

/* Yes it is awkward to put this here but I don't feel like making an entire file for 2 functions */
/* Prefixing with `OSX` to avoid any possible header collisions in the future */
void OSXShowInFinder(const char *path);
void OSXOpenURL(const char *url);

#ifdef __cplusplus
}
#endif
