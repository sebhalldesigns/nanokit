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

#define GLIDE_S 0.07        /* a list that moved by itself this recently is still moving */

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

@interface NKScrollProxy : UIScrollView <UIScrollViewDelegate>
@property (nonatomic) int handle;           /* nanokit scrollable being driven, or -1 */
@property (nonatomic) BOOL across;          /* horizontal scrolling */
@property (nonatomic) float cross;          /* the offset on the other axis, left as it is */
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
static bool (*g_takes_touch)(float x, float y);
static CFTimeInterval g_glided;     /* when the list last moved by itself (deceleration, bounce) */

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
    CGPoint v = [self.panGestureRecognizer velocityInView:host];
    float px = (float)(p.x - g_origin.x), py = (float)(p.y - g_origin.y);
    int h = fabs(v.x) > fabs(v.y) ? nk_scrollable_axis_at(px, py, true) : -1;
    BOOL across = h >= 0;
    if (!across)
    {
        h = nk_scrollable_axis_at(px, py, false);
    }
    nk_rect_t vp;
    float cw = 0, ch = 0, ox = 0, oy = 0;
    if (h < 0 || !nk_scroll_info(h, &vp, &cw, &ch, &ox, &oy))
    {
        /* A list still moving from an earlier pan carries on: it must not stop halfway, or past its edge. */
        if (!self.decelerating) { self.handle = -1; }
        return NO;
    }
    /* A finger on a list that is still moving: UIKit starts this pan at touch-down, and catches the list where it
       is, bounce included. Setting anything up again here would end the bounce and snap the list to its edge. */
    CGRect frame = CGRectMake(vp.x + g_origin.x, vp.y + g_origin.y, vp.w, vp.h);
    CGSize size = across ? CGSizeMake(cw, vp.h) : CGSizeMake(vp.w, ch);
    float at = (float)(across ? self.contentOffset.x : self.contentOffset.y);
    if (self.decelerating && h == self.handle && across == self.across && CGRectEqualToRect(frame, self.frame) &&
        CGSizeEqualToSize(size, self.contentSize) && fabsf(at - (across ? ox : oy)) < 1.0f)
    {
        return [super gestureRecognizerShouldBegin:g];
    }
    /* Retarget the scroll view at this element. setContentOffset:animated:NO also stops a
       deceleration still running for the previous one. */
    self.configuring = YES;
    self.handle = h;
    self.frame = frame;
    self.across = across;
    self.alwaysBounceVertical = !across;
    self.contentSize = size;
    self.cross = across ? oy : ox;
    [self setContentOffset:across ? CGPointMake(ox, 0) : CGPointMake(0, oy) animated:NO];
    nk_scroll_hold(h);
    self.configuring = NO;
    return [super gestureRecognizerShouldBegin:g];
}

/* The scroll view is its pan recognizer's delegate. A touch the recognizer never gets, it cannot cancel either. */
- (BOOL)gestureRecognizer:(UIGestureRecognizer *)g shouldReceiveTouch:(UITouch *)touch
{
    (void)g;
    CGPoint p = [touch locationInView:g_host_view];
    return !(g_takes_touch && g_takes_touch((float)(p.x - g_origin.x), (float)(p.y - g_origin.y)));
}

- (void)scrollViewDidScroll:(UIScrollView *)sv
{
    (void)sv;
    if (self.configuring || self.handle < 0)
    {
        return;
    }
    if (!self.tracking) { g_glided = CACurrentMediaTime(); }
    /* Not clamped by nanokit: overscroll (rubber band) shows as shifted content. */
    float along = (float)(self.across ? self.contentOffset.x : self.contentOffset.y);
    if (nk_scroll_set(self.handle, self.across ? along : self.cross, self.across ? self.cross : along) && g_redraw)
    {
        g_redraw(g_redraw_user);
    }
}

- (void)scrollViewWillBeginDragging:(UIScrollView *)sv
{
    (void)sv;
    nk_scroll_hold(self.handle);
}

- (void)scrollViewDidEndDragging:(UIScrollView *)sv willDecelerate:(BOOL)more
{
    (void)sv;
    if (!more)
    {
        nk_scroll_hold(-1);
    }
}

- (void)scrollViewDidEndDecelerating:(UIScrollView *)sv
{
    (void)sv;
    /* Also sent when a finger catches the moving list: it is still held then */
    if (!self.tracking && !self.dragging) { nk_scroll_hold(-1); }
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

void nk_scroll_ios_set_filter(bool (*takes_touch)(float x, float y))
{
    g_takes_touch = takes_touch;
}

float nk_scroll_ios_offset(void)
{
    return g_proxy ? (float)(g_proxy.across ? g_proxy.contentOffset.x : g_proxy.contentOffset.y) : 0.0f;
}

bool nk_scroll_ios_catches(float x, float y)
{
    return g_proxy && g_proxy.handle >= 0 && CACurrentMediaTime() - g_glided < GLIDE_S &&
           CGRectContainsPoint(g_proxy.frame, CGPointMake(x + g_origin.x, y + g_origin.y));
}
