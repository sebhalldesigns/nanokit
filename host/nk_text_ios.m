/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_text_ios.m
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  iOS: native text editing for <input>/<textarea>
**
** While nanokit reports a focused field (nk_focus_info), a transparent UITextField (input)
** or UITextView (textarea) sits exactly over its content box, in the same font size and
** colour, and is first responder: UIKit does the editing (keyboard, autocorrect, selection,
** IME, dictation). Every native change goes back with nk_focus_set_value (JS `input`), value
** writes from JS come forward by version. nanokit keeps drawing the box and the placeholder,
** but not the text. The editor is repositioned every frame, so it follows scrolling.
** Uses only the public nanokit API. ARC.
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#import <UIKit/UIKit.h>
#import <CoreText/CoreText.h>

#include <nanokit.h>
#include "nk_text_ios.h"

#include <stdlib.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/* Fonts compiled into nanokit (nk_embed_resources in CMakeLists.txt). */
extern const nk_resource_t nk_font_res[];
extern const size_t nk_font_res_count;

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

@interface NKTextDelegate : NSObject <UITextFieldDelegate, UITextViewDelegate>
@end

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static __weak UIView *g_host;
static nk_text_ios_redraw_fn g_redraw;
static void *g_redraw_user;
static NKTextDelegate *g_delegate;
static UITextField *g_field;
static UITextView *g_view;
static nk_field_kind_t g_kind;
static uint32_t g_version;          /* value version the native editor shows */
static NSString *g_font_name;       /* registered Inter PostScript name, or nil */
static char *g_debug_text;          /* --type-native */
static float g_keyboard_h = -1.0f;
static int g_bench;                 /* --type-bench: characters left to type */
static NSTimer *g_bench_timer;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static void bench_key(void);

static void redraw(void)
{
    if (g_redraw)
    {
        g_redraw(g_redraw_user);
    }
}

static UIFont *font_of(float size)
{
    UIFont *f = g_font_name ? [UIFont fontWithName:g_font_name size:size] : nil;
    return f ? f : [UIFont systemFontOfSize:size];
}

static UIColor *color_of(uint32_t rgba)
{
    return [UIColor colorWithRed:((rgba >> 24) & 255) / 255.0 green:((rgba >> 16) & 255) / 255.0
                            blue:((rgba >> 8) & 255) / 255.0 alpha:(rgba & 255) / 255.0];
}

static void register_inter(void)
{
    for (size_t i = 0; i < nk_font_res_count; i++)
    {
        if (strcmp(nk_font_res[i].name, "Inter-Regular.ttf"))
        {
            continue;
        }
        CGDataProviderRef dp = CGDataProviderCreateWithData(NULL, nk_font_res[i].data, nk_font_res[i].size, NULL);
        CGFontRef cg = dp ? CGFontCreateWithDataProvider(dp) : NULL;
        if (cg)
        {
            CFErrorRef err = NULL;
            CFStringRef ps = CGFontCopyPostScriptName(cg);
            /* Already registered (a second init) is fine: the name still resolves. */
            CTFontManagerRegisterGraphicsFont(cg, &err);
            if (err) { CFRelease(err); }
            g_font_name = ps ? (__bridge_transfer NSString *)ps : nil;
            CGFontRelease(cg);
        }
        if (dp) { CGDataProviderRelease(dp); }
    }
}

/* Text attributes matching nanokit: font, colour, fixed line height with the glyphs centred. */
static NSDictionary *text_attrs(const nk_focus_info_t *fi)
{
    UIFont *font = font_of(fi->font_size);
    NSMutableParagraphStyle *ps = [[NSMutableParagraphStyle alloc] init];
    ps.minimumLineHeight = fi->line_height;
    ps.maximumLineHeight = fi->line_height;
    CGFloat off = (fi->line_height - font.lineHeight) * 0.25;
    return @{ NSFontAttributeName: font, NSForegroundColorAttributeName: color_of(fi->color),
              NSParagraphStyleAttributeName: ps, NSBaselineOffsetAttributeName: @(off) };
}

static NSString *nsstr(const char *s, size_t len)
{
    NSString *r = [[NSString alloc] initWithBytes:s length:len encoding:NSUTF8StringEncoding];
    return r ? r : @"";
}

static void remove_editor(void)
{
    UIView *v = g_field ? (UIView *)g_field : (UIView *)g_view;
    g_field = nil;
    g_view = nil;
    g_kind = NK_FIELD_NONE;
    if (v)
    {
        [v resignFirstResponder];
        [v removeFromSuperview];
    }
}

/* The native text changed (typing, paste, autocorrect, dictation): nanokit's value follows. */
static void native_changed(NSString *text)
{
    CFTimeInterval t0 = CACurrentMediaTime();
    const char *u = text.UTF8String;
    CFTimeInterval t1 = CACurrentMediaTime();
    bool dirty = nk_focus_set_value(u ? u : "");
    if (g_bench > 0)
    {
        NSLog(@"  native_changed: UTF8String %.3f ms, nk_focus_set_value %.3f ms, redraw %d", (t1 - t0) * 1e3,
              (CACurrentMediaTime() - t1) * 1e3, dirty);
    }
    /* Always take the new version, so the next sync doesn't mistake this edit for a JS write. */
    nk_focus_info_t fi;
    if (nk_focus_info(&fi))
    {
        g_version = fi.version;
    }
    if (dirty)
    {
        redraw();
    }
}

/* Return key: JS keydown Enter. Returns true if a handler prevented the default. */
static bool native_return(void)
{
    bool prevented = false;
    nk_key_down(NK_KEY_ENTER, 0, &prevented);
    redraw();
    return prevented;
}

static void create_editor(const nk_focus_info_t *fi, UIView *host)
{
    NSString *text = nsstr(fi->value, fi->len);
    NSDictionary *attrs = text_attrs(fi);
    if (fi->kind == NK_FIELD_TEXTAREA)
    {
        UITextView *tv = [[UITextView alloc] initWithFrame:CGRectZero];
        tv.backgroundColor = UIColor.clearColor;
        tv.textContainerInset = UIEdgeInsetsZero;
        tv.textContainer.lineFragmentPadding = 0;
        tv.autocapitalizationType = UITextAutocapitalizationTypeSentences;
        tv.typingAttributes = attrs;
        tv.attributedText = [[NSAttributedString alloc] initWithString:text attributes:attrs];
        tv.tintColor = color_of(fi->color);
        tv.delegate = g_delegate;
        tv.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
        g_view = tv;
    }
    else
    {
        UITextField *tf = [[UITextField alloc] initWithFrame:CGRectZero];
        tf.backgroundColor = UIColor.clearColor;
        tf.borderStyle = UITextBorderStyleNone;
        tf.font = attrs[NSFontAttributeName];
        tf.textColor = color_of(fi->color);
        tf.tintColor = color_of(fi->color);
        tf.secureTextEntry = fi->kind == NK_FIELD_PASSWORD;
        if (fi->kind == NK_FIELD_PASSWORD)
        {
            tf.autocapitalizationType = UITextAutocapitalizationTypeNone;
            tf.autocorrectionType = UITextAutocorrectionTypeNo;
        }
        tf.text = text;
        tf.delegate = g_delegate;
        [tf addTarget:g_delegate action:@selector(fieldChanged:) forControlEvents:UIControlEventEditingChanged];
        g_field = tf;
    }
    g_kind = fi->kind;
    g_version = fi->version;
    UIView *v = g_field ? (UIView *)g_field : (UIView *)g_view;
    [host addSubview:v];
}

@implementation NKTextDelegate

- (void)fieldChanged:(UITextField *)tf
{
    native_changed(tf.text);
}

- (BOOL)textFieldShouldReturn:(UITextField *)tf
{
    (void)tf;
    if (!native_return())
    {
        nk_blur();      /* a single-line field is done on Return, unless JS took the key */
        redraw();
    }
    return NO;
}

- (void)textViewDidChange:(UITextView *)tv
{
    native_changed(tv.text);
}

- (BOOL)textView:(UITextView *)tv shouldChangeTextInRange:(NSRange)r replacementText:(NSString *)t
{
    (void)tv; (void)r;
    if ([t isEqualToString:@"\n"])
    {
        return !native_return();
    }
    return YES;
}

- (void)keyboardChanged:(NSNotification *)n
{
    UIView *host = g_host;
    if (!host)
    {
        return;
    }
    float h = 0.0f;
    if (![n.name isEqualToString:UIKeyboardWillHideNotification])
    {
        CGRect end = [n.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];
        CGRect local = [host convertRect:end fromView:nil];
        h = (float)fmax(0.0, CGRectGetMaxY(host.bounds) - CGRectGetMinY(local));
    }
    if (h == g_keyboard_h)
    {
        return;
    }
    g_keyboard_h = h;
    char json[64];
    snprintf(json, sizeof json, "{\"height\":%.0f}", h);
    nk_js_emit("keyboard", json);
    redraw();
}

@end

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_text_ios_init(void *uiwindow, nk_text_ios_redraw_fn request_redraw, void *user)
{
    g_host = (__bridge UIView *)uiwindow;
    g_redraw = request_redraw;
    g_redraw_user = user;
    nk_set_native_text_editing(true);
    if (!g_delegate)
    {
        g_delegate = [[NKTextDelegate alloc] init];
        register_inter();
        NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
        [nc addObserver:g_delegate selector:@selector(keyboardChanged:) name:UIKeyboardWillChangeFrameNotification object:nil];
        [nc addObserver:g_delegate selector:@selector(keyboardChanged:) name:UIKeyboardWillHideNotification object:nil];
    }
}

void nk_text_ios_sync(void)
{
    UIView *host = g_host;
    nk_focus_info_t fi;
    bool on = host && nk_focus_info(&fi);
    if (!on || fi.kind != g_kind)
    {
        remove_editor();
    }
    if (!on)
    {
        return;
    }
    if (!g_field && !g_view)
    {
        create_editor(&fi, host);
    }
    UIView *v = g_field ? (UIView *)g_field : (UIView *)g_view;
    CGRect r = CGRectMake(fi.content.x, fi.content.y, fi.content.w, fi.content.h);
    if (!CGRectEqualToRect(v.frame, r))
    {
        v.frame = r;
    }
    if (fi.version != g_version)
    {
        /* JS wrote the value: show it (the caret goes to the end, as in browsers). */
        NSString *text = nsstr(fi.value, fi.len);
        if (g_field) { g_field.text = text; }
        else { g_view.attributedText = [[NSAttributedString alloc] initWithString:text attributes:text_attrs(&fi)]; }
        g_version = fi.version;
    }
    if (!v.isFirstResponder)
    {
        [v becomeFirstResponder];
    }
    if (g_bench > 0 && !g_bench_timer)
    {
        g_bench_timer = [NSTimer scheduledTimerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *t) { (void)t; bench_key(); }];
    }
    if (g_debug_text)
    {
        NSString *t = [NSString stringWithUTF8String:g_debug_text];
        free(g_debug_text);
        g_debug_text = NULL;
        if (g_field) { g_field.text = [g_field.text stringByAppendingString:t]; native_changed(g_field.text); }
        else { [g_view insertText:t]; native_changed(g_view.text); }
    }
}

static void bench_key(void)
{
    if (g_bench <= 0 || (!g_field && !g_view))
    {
        [g_bench_timer invalidate];
        g_bench_timer = nil;
        return;
    }
    NSString *c = (g_bench % 6 == 0) ? @" " : @"a";
    CFTimeInterval t0 = CACurrentMediaTime();
    if (g_field) { [g_field insertText:c]; }
    else { [g_view insertText:c]; }
    CFTimeInterval t1 = CACurrentMediaTime();
    NSLog(@"key: insertText + delegate %.3f ms", (t1 - t0) * 1e3);
    g_bench--;
}

void nk_text_ios_debug_bench(int n)
{
    g_bench = n;
}

void nk_text_ios_debug_type(const char *utf8)
{
    free(g_debug_text);
    g_debug_text = utf8 ? strdup(utf8) : NULL;
}
