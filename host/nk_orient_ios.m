/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_orient_ios.m
** Module       :  host
** Author       :  SH
** Created      :  2026-12-14 (YYYY-MM-DD)
** License      :  MIT
** Description  :  iOS: debug-only orientation request (--orientation launch argument), so rotation
**                 can be tested headlessly in the simulator. ARC.
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#import <UIKit/UIKit.h>

#include <string.h>
#include "nk_orient_ios.h"

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

bool nk_orient_ios_request(void *uiwindow, const char *name)
{
    UIInterfaceOrientationMask mask;
    if (!strcmp(name, "portrait")) { mask = UIInterfaceOrientationMaskPortrait; }
    else if (!strcmp(name, "upside-down")) { mask = UIInterfaceOrientationMaskPortraitUpsideDown; }
    else if (!strcmp(name, "landscape-left")) { mask = UIInterfaceOrientationMaskLandscapeLeft; }
    else if (!strcmp(name, "landscape-right")) { mask = UIInterfaceOrientationMaskLandscapeRight; }
    else return false;
    UIWindowScene *scene = ((__bridge UIView *)uiwindow).window.windowScene;
    if (!scene && [(__bridge id)uiwindow isKindOfClass:UIWindow.class])
    {
        scene = ((__bridge UIWindow *)uiwindow).windowScene;
    }
    if (!scene) return false;
    UIWindowSceneGeometryPreferencesIOS *prefs =
        [[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:mask];
    [scene requestGeometryUpdateWithPreferences:prefs errorHandler:^(NSError *e) {
        NSLog(@"nanokit: orientation request failed: %@", e);
    }];
    return true;
}
