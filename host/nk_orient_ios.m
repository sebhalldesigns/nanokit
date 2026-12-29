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
**                 can be tested headlessly in the simulator; room for the window's buttons. ARC.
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

bool nk_orient_ios_corners(void *uiwindow, float *left, float *right)
{
    if (@available(iOS 26.0, *))
    {
        UIView *view = ((__bridge UIWindow *)uiwindow).rootViewController.view;
        if (!view) return false;
        UIViewLayoutRegion *region = [UIViewLayoutRegion safeAreaLayoutRegionWithCornerAdaptation:UIViewLayoutRegionAdaptivityAxisHorizontal];
        const UIEdgeInsets i = [view edgeInsetsForLayoutRegion:region];
        *left = (float)i.left;
        *right = (float)i.right;
        return true;
    }
    return false;
}

bool nk_orient_ios_fit(void *uiwindow)
{
    UIWindow *window = (__bridge UIWindow *)uiwindow;
    UIView *view = window.rootViewController.view;
    if (!window.windowScene || !view) return false;
    bool changed = false;
    const CGRect scene = window.windowScene.coordinateSpace.bounds;
    if (scene.size.width > 0 && !CGSizeEqualToSize(window.bounds.size, scene.size))
    {
        NSLog(@"nanokit: window %@ made to fit %@", NSStringFromCGRect(window.frame), NSStringFromCGRect(scene));
        window.frame = scene;
        changed = true;
    }
    if (!CGRectEqualToRect(view.frame, window.bounds))
    {
        NSLog(@"nanokit: view %@ made to fit %@", NSStringFromCGRect(view.frame), NSStringFromCGRect(window.bounds));
        view.frame = window.bounds;
        changed = true;
    }
    if (changed) { [view setNeedsLayout]; [view layoutIfNeeded]; }
    return changed;
}
