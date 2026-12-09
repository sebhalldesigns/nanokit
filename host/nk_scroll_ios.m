/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_scroll_ios.m
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  iOS: drive nanokit scroll containers with a hidden UIScrollView
**
** Technique from WWDC 2014 "Advanced Scrollviews and Touch Handling Techniques":
** one hidden UIScrollView whose panGestureRecognizer is moved onto the SDL view.
** When a pan starts over a nanokit scrollable, the scroll view is configured for
** that element (viewport, content size, offset); its offset changes (drag,
** deceleration, bounce) are fed back with nk_scroll_set. The pan's default
** cancelsTouchesInView makes UIKit cancel the SDL view's touches once a scroll
** is recognised, so taps vs scrolls are disambiguated natively.
** Vertical only for now. Uses only the public nanokit API. ARC.
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#import <UIKit/UIKit.h>

#include <nanokit.h>
#include "nk_scroll_ios.h"

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

@interface NKScrollProxy : UIScrollView <UIScrollViewDelegate>
@property (nonatomic) int handle;           /* nanokit scrollable being driven, or -1 */
@property (nonatomic) BOOL configuring;     /* ignore offset callbacks while set up */
@end

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static NKScrollProxy *g_proxy;
static __weak UIView *g_host_view;
static nk_scroll_ios_redraw_fn g_redraw;
static void *g_redraw_user;
static CGPoint g_origin;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

@implementation NKScrollProxy

- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)g
{
    if (g != self.panGestureRecognizer)
    {
        return [super gestureRecognizerShouldBegin:g];
    }
    UIView *host = g_host_view;
    if (!host)
    {
        return NO;
    }
    CGPoint p = [g locationInView:host];
    int h = nk_scrollable_at((float)(p.x - g_origin.x), (float)(p.y - g_origin.y));
    if (h < 0)
    {
        self.handle = -1;
        return NO;
    }
    nk_rect_t vp;
    float cw = 0, ch = 0, ox = 0, oy = 0;
    if (!nk_scroll_info(h, &vp, &cw, &ch, &ox, &oy))
    {
        self.handle = -1;
        return NO;
    }
    /* Retarget the scroll view at this element. setContentOffset:animated:NO also stops a
       deceleration still running for the previous one. */
    self.configuring = YES;
    self.handle = h;
    self.frame = CGRectMake(vp.x + g_origin.x, vp.y + g_origin.y, vp.w, vp.h);
    self.contentSize = CGSizeMake(vp.w, ch);
    [self setContentOffset:CGPointMake(0, oy) animated:NO];
    self.configuring = NO;
    return [super gestureRecognizerShouldBegin:g];
}

- (void)scrollViewDidScroll:(UIScrollView *)sv
{
    (void)sv;
    if (self.configuring || self.handle < 0)
    {
        return;
    }
    /* Not clamped by nanokit: overscroll (rubber band) shows as shifted content. */
    if (nk_scroll_set(self.handle, 0.0f, (float)self.contentOffset.y) && g_redraw)
    {
        g_redraw(g_redraw_user);
    }
}

@end

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_scroll_ios_init(void *uiview, nk_scroll_ios_redraw_fn request_redraw, void *user)
{
    UIView *host = (__bridge UIView *)uiview;
    g_host_view = host;
    g_redraw = request_redraw;
    g_redraw_user = user;
    if (g_proxy)
    {
        [g_proxy.panGestureRecognizer.view removeGestureRecognizer:g_proxy.panGestureRecognizer];
        [g_proxy removeFromSuperview];
    }
    NKScrollProxy *sv = [[NKScrollProxy alloc] initWithFrame:CGRectZero];
    sv.handle = -1;
    sv.delegate = sv;
    sv.hidden = YES;
    sv.alwaysBounceVertical = YES;
    sv.alwaysBounceHorizontal = NO;
    sv.showsVerticalScrollIndicator = NO;   /* nanokit draws its own indicator */
    sv.showsHorizontalScrollIndicator = NO;
    sv.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
    sv.scrollsToTop = NO;
    [host addSubview:sv];                   /* in the window, so deceleration runs */
    [host addGestureRecognizer:sv.panGestureRecognizer];
    g_proxy = sv;
}

void nk_scroll_ios_set_page_origin(float x, float y)
{
    g_origin = CGPointMake(x, y);
}
