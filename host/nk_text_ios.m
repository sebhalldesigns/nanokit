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
#include <strings.h>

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
static NSMutableDictionary<NSString *, NSString *> *g_font_names;   /* resource file -> PostScript name */
static char *g_debug_text;          /* --type-native */
static float g_keyboard_h = -1.0f;
static int g_bench;                 /* --type-bench: characters left to type */
static NSTimer *g_bench_timer;
static NSUInteger g_edit_loc, g_edit_len;   /* range of the edit in flight in the textarea */
static BOOL g_scroll_set;           /* the textarea's initial scroll offset has been applied */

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

static UIFont *font_of(const char *file, float size)
{
    NSString *ps = file ? g_font_names[[NSString stringWithUTF8String:file]] : nil;
    UIFont *f = ps ? [UIFont fontWithName:ps size:size] : nil;
    if (!f)
    {
        return [UIFont systemFontOfSize:size];
    }
    return f;
}

static UIColor *color_of(uint32_t rgba)
{
    return [UIColor colorWithRed:((rgba >> 24) & 255) / 255.0 green:((rgba >> 16) & 255) / 255.0
                            blue:((rgba >> 8) & 255) / 255.0 alpha:(rgba & 255) / 255.0];
}

static void register_inter(void)
{
    /* Every bundled Inter / Inter Display weight, so the editor uses the file nanokit draws with. */
    g_font_names = [NSMutableDictionary dictionary];
    for (size_t i = 0; i < nk_font_res_count; i++)
    {
        const char *n = nk_font_res[i].name;
        if (strncmp(n, "Inter", 5))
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
            if (ps)
            {
                g_font_names[[NSString stringWithUTF8String:n]] = (__bridge_transfer NSString *)ps;
            }
            CGFontRelease(cg);
        }
        if (dp) { CGDataProviderRelease(dp); }
    }
}

/* Distance from a line's top to its baseline when UIKit lays out a fixed-height line (minimum =
   maximum line height) in this font: measured, as UIKit's placement of the slack differs by OS. */
static CGFloat uikit_baseline(UIFont *font, NSParagraphStyle *ps)
{
    NSTextStorage *ts = [[NSTextStorage alloc] initWithString:@"Hx" attributes:@{ NSFontAttributeName: font, NSParagraphStyleAttributeName: ps }];
    NSLayoutManager *lm = [[NSLayoutManager alloc] init];
    NSTextContainer *tc = [[NSTextContainer alloc] initWithSize:CGSizeMake(1000, 1000)];
    tc.lineFragmentPadding = 0;
    [lm addTextContainer:tc];
    [ts addLayoutManager:lm];
    [lm ensureLayoutForTextContainer:tc];
    CGRect lf = [lm lineFragmentRectForGlyphAtIndex:0 effectiveRange:NULL];
    return lf.origin.y + [lm locationForGlyphAtIndex:0].y;
}


/* nanokit advances every glyph by a whole number of device pixels (fontstash rounds each advance,
   no kerning) plus the letter-spacing. UIKit uses the exact advance, so the native text drifts and
   wraps differently. The fix: give each character the kern that makes its advance equal to
   nanokit's, i.e. round_px(adv) / scale - adv + letter-spacing (points). */
typedef struct
{
    CTFontRef ct;               /* the font at 1000 pt: advances in thousandths of an em */
    float size_px;              /* font size in device pixels, as nanokit hands it to fontstash */
    float scale;                /* device pixels per point */
    float spacing;              /* letter-spacing, points */
    float size;                 /* font size, points */
    CGFloat cache[0x300];
    unsigned char have[0x300];
} kern_ctx_t;

static kern_ctx_t g_kc;

static void kern_setup(const nk_focus_info_t *fi)
{
    if (g_kc.ct) { CFRelease(g_kc.ct); }
    UIFont *f1000 = font_of(fi->font_file, 1000.0f);
    g_kc.ct = (CTFontRef)CFRetain((__bridge CTFontRef)f1000);
    g_kc.scale = (float)UIScreen.mainScreen.nativeScale;
    g_kc.size = fi->font_size;
    g_kc.size_px = fi->font_size * g_kc.scale;
    g_kc.spacing = fi->letter_spacing;
    memset(g_kc.have, 0, sizeof g_kc.have);
}

static CGFloat kern_of(unichar c)
{
    if (c < 0x300 && g_kc.have[c]) { return g_kc.cache[c]; }
    CGFloat k = g_kc.spacing;
    UniChar u = c;
    CGGlyph g;
    if (g_kc.ct && CTFontGetGlyphsForCharacters(g_kc.ct, &u, &g, 1) && g)
    {
        CGSize adv;
        CTFontGetAdvancesForGlyphs(g_kc.ct, kCTFontOrientationHorizontal, &g, &adv, 1);
        double em = adv.width / 1000.0;
        /* fontstash: xadv = (short)(px_advance * 10), then (int)(xadv / 10 + 0.5) */
        int tenth = (int)(em * g_kc.size_px * 10.0);
        double px = (double)(int)(tenth / 10.0 + 0.5);
        k = px / g_kc.scale - em * g_kc.size + g_kc.spacing;
    }
    if (c < 0x300) { g_kc.cache[c] = k; g_kc.have[c] = 1; }
    return k;
}

/* Give every character in the range its own run and kern. A run of one character is shaped alone,
   so CoreText applies no pair kerning, ligatures or contextual alternates across it (nanokit does no
   OpenType shaping), and the kern makes its advance nanokit's. The run id is unique, so neighbours
   never merge into one run, whatever was there before an edit. */
static void apply_kern(NSMutableAttributedString *as, NSRange r)
{
    static NSUInteger run_id;
    NSString *s = as.string;
    NSUInteger len = as.length;
    NSUInteger i = r.location, end = NSMaxRange(r) <= len ? NSMaxRange(r) : len;
    /* Widen to whole words (UIKit snaps kerns to device pixels, so a sub-pixel kern is carried over the
       word and the rounding error does not accumulate along the line). */
    while (i > 0 && ![[NSCharacterSet whitespaceAndNewlineCharacterSet] characterIsMember:[s characterAtIndex:i - 1]]) { i--; }
    while (end > 0 && end < len && ![[NSCharacterSet whitespaceAndNewlineCharacterSet] characterIsMember:[s characterAtIndex:end - 1]]) { end++; }
    double sc = g_kc.scale > 0 ? g_kc.scale : 1.0;
    [as beginEditing];
    double want = 0, done = 0;
    for (; i < end; i++)
    {
        unichar c = [s characterAtIndex:i];
        want += kern_of(c);
        double target = round(want * sc) / sc;
        double k = target - done;
        done = target;
        if ([[NSCharacterSet whitespaceAndNewlineCharacterSet] characterIsMember:c]) { want = done = 0; }
        [as addAttributes:@{ NSKernAttributeName: @(k), @"nk.run": @(run_id++) } range:NSMakeRange(i, 1)];
    }
    [as endEditing];
}

/* Attributes of a single-line field's runs (its line height is the field's own, no paragraph style). */
static NSDictionary *field_attrs(const nk_focus_info_t *fi)
{
    return @{ NSFontAttributeName: font_of(fi->font_file, fi->font_size), NSForegroundColorAttributeName: color_of(fi->color),
              NSLigatureAttributeName: @0 };
}

/* After a native edit of a single-line field: kern the typed characters (caret kept; not while an IME
   is composing). */
static void field_refresh(UITextField *tf)
{
    if (tf.markedTextRange || tf.secureTextEntry)
    {
        return;
    }
    UITextRange *sel = tf.selectedTextRange;
    NSInteger a = [tf offsetFromPosition:tf.beginningOfDocument toPosition:sel.start];
    NSInteger b = [tf offsetFromPosition:tf.beginningOfDocument toPosition:sel.end];
    NSMutableAttributedString *as = [tf.attributedText mutableCopy];
    apply_kern(as, NSMakeRange(0, as.length));
    tf.attributedText = as;
    UITextPosition *p0 = [tf positionFromPosition:tf.beginningOfDocument offset:a];
    UITextPosition *p1 = [tf positionFromPosition:tf.beginningOfDocument offset:b];
    if (p0 && p1)
    {
        tf.selectedTextRange = [tf textRangeFromPosition:p0 toPosition:p1];
    }
}

static NSAttributedString *kerned(NSString *text, NSDictionary *attrs)
{
    NSMutableAttributedString *as = [[NSMutableAttributedString alloc] initWithString:text attributes:attrs];
    apply_kern(as, NSMakeRange(0, as.length));
    return as;
}

static NSMutableParagraphStyle *para_style(const nk_focus_info_t *fi)
{
    NSMutableParagraphStyle *ps = [[NSMutableParagraphStyle alloc] init];
    ps.minimumLineHeight = fi->line_height;
    ps.maximumLineHeight = fi->line_height;
    ps.lineBreakMode = NSLineBreakByWordWrapping;
    return ps;
}

/* How far UIKit's first baseline sits below nanokit's (px; the glyphs must move up by this). UIKit puts
   the slack of a fixed-height line above the glyphs, nanokit splits it evenly. It is the same for
   every line, so the editor applies it once as a negative top text inset. */
static CGFloat baseline_shift(const nk_focus_info_t *fi)
{
    return uikit_baseline(font_of(fi->font_file, fi->font_size), para_style(fi)) - fi->baseline;
}

/* Text attributes matching nanokit: its font file, colour, letter-spacing and fixed line height.
   Kerning and ligatures off: nanokit does no OpenType shaping. */
static NSDictionary *text_attrs(const nk_focus_info_t *fi)
{
    return @{ NSFontAttributeName: font_of(fi->font_file, fi->font_size),
              NSForegroundColorAttributeName: color_of(fi->color),
              NSParagraphStyleAttributeName: para_style(fi),
              NSKernAttributeName: @(fi->letter_spacing), NSLigatureAttributeName: @0 };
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

/* The editor's frame. A textarea covers its padding box (its inset reproduces the padding). A text
   field covers the content box, moved so UITextField's vertically centred line has nanokit's baseline. */
static CGRect frame_for(const nk_focus_info_t *fi)
{
    if (fi->kind == NK_FIELD_TEXTAREA)
    {
        return CGRectMake(fi->content.x - fi->pad_l, fi->content.y - fi->pad_t,
                          fi->content.w + fi->pad_l + fi->pad_r, fi->content.h + fi->pad_t + fi->pad_b);
    }
    UIFont *font = font_of(fi->font_file, fi->font_size);
    CGFloat actual = (fi->content.h - font.lineHeight) * 0.5 + font.ascender;
    return CGRectMake(fi->content.x, fi->content.y + (fi->baseline - actual), fi->content.w, fi->content.h);
}

static bool attr_is(const char *v, const char *want)
{
    return v && !strcasecmp(v, want);
}

/* autocorrect / autocapitalize / spellcheck attributes, as Safari on iOS reads them. Autocorrect off
   also turns off smart quotes, dashes and spacing (they rewrite what was typed, e.g. in a word quiz). */
static void apply_traits(id<UITextInputTraits> t, const nk_focus_info_t *fi)
{
    if (attr_is(fi->autocorrect, "off") || attr_is(fi->autocorrect, "false"))
    {
        t.autocorrectionType = UITextAutocorrectionTypeNo;
        t.smartQuotesType = UITextSmartQuotesTypeNo;
        t.smartDashesType = UITextSmartDashesTypeNo;
        t.smartInsertDeleteType = UITextSmartInsertDeleteTypeNo;
    }
    else if (attr_is(fi->autocorrect, "on") || attr_is(fi->autocorrect, "true"))
    {
        t.autocorrectionType = UITextAutocorrectionTypeYes;
    }
    const char *c = fi->autocapitalize;
    if (attr_is(c, "off") || attr_is(c, "none")) t.autocapitalizationType = UITextAutocapitalizationTypeNone;
    else if (attr_is(c, "words")) t.autocapitalizationType = UITextAutocapitalizationTypeWords;
    else if (attr_is(c, "characters")) t.autocapitalizationType = UITextAutocapitalizationTypeAllCharacters;
    else if (attr_is(c, "sentences") || attr_is(c, "on")) t.autocapitalizationType = UITextAutocapitalizationTypeSentences;
    if (attr_is(fi->spellcheck, "false")) t.spellCheckingType = UITextSpellCheckingTypeNo;
    else if (attr_is(fi->spellcheck, "true")) t.spellCheckingType = UITextSpellCheckingTypeYes;
}

static void create_editor(const nk_focus_info_t *fi, UIView *host)
{
    NSString *text = nsstr(fi->value, fi->len);
    kern_setup(fi);
    NSDictionary *attrs = text_attrs(fi);
    if (fi->kind == NK_FIELD_TEXTAREA)
    {
        UITextView *tv = [[UITextView alloc] initWithFrame:CGRectZero];
        tv.backgroundColor = UIColor.clearColor;
        /* The view covers the padding box and insets its text by the padding, so the text scrolls under
           it exactly as nanokit's does. */
        tv.textContainerInset = UIEdgeInsetsMake(fi->pad_t - baseline_shift(fi), fi->pad_l, fi->pad_b + baseline_shift(fi), fi->pad_r);
        tv.textContainer.lineFragmentPadding = 0;
        tv.autocapitalizationType = UITextAutocapitalizationTypeSentences;
        apply_traits(tv, fi);
        tv.typingAttributes = attrs;
        tv.attributedText = kerned(text, attrs);
        tv.tintColor = color_of(fi->color);
        tv.delegate = g_delegate;
        tv.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
        tv.showsVerticalScrollIndicator = NO;
        tv.scrollsToTop = NO;
        tv.layer.masksToBounds = YES;
        g_scroll_set = NO;
        g_view = tv;
    }
    else
    {
        UITextField *tf = [[UITextField alloc] initWithFrame:CGRectZero];
        tf.backgroundColor = UIColor.clearColor;
        tf.borderStyle = UITextBorderStyleNone;
        tf.defaultTextAttributes = @{ NSFontAttributeName: attrs[NSFontAttributeName],
                                     NSForegroundColorAttributeName: color_of(fi->color),
                                     NSKernAttributeName: attrs[NSKernAttributeName] };
        tf.textColor = color_of(fi->color);
        tf.tintColor = color_of(fi->color);
        tf.secureTextEntry = fi->kind == NK_FIELD_PASSWORD;
        if (fi->kind == NK_FIELD_PASSWORD)
        {
            tf.autocapitalizationType = UITextAutocapitalizationTypeNone;
            tf.autocorrectionType = UITextAutocorrectionTypeNo;
        }
        else
        {
            apply_traits(tf, fi);
        }
        tf.attributedText = kerned(text, field_attrs(fi));
        tf.delegate = g_delegate;
        [tf addTarget:g_delegate action:@selector(fieldChanged:) forControlEvents:UIControlEventEditingChanged];
        g_field = tf;
    }
    /* Start with nanokit's selection (the press placed the caret), not UIKit's default at the end. */
    NSUInteger ua = nsstr(fi->value, fi->caret < fi->len ? fi->caret : fi->len).length;
    NSUInteger ub = nsstr(fi->value, fi->anchor < fi->len ? fi->anchor : fi->len).length;
    NSUInteger lo = ua < ub ? ua : ub, hi = ua < ub ? ub : ua;
    if (g_view)
    {
        g_view.selectedRange = NSMakeRange(lo, hi - lo);
    }
    else
    {
        UITextPosition *p0 = [g_field positionFromPosition:g_field.beginningOfDocument offset:(NSInteger)lo];
        UITextPosition *p1 = [g_field positionFromPosition:g_field.beginningOfDocument offset:(NSInteger)hi];
        if (p0 && p1) { g_field.selectedTextRange = [g_field textRangeFromPosition:p0 toPosition:p1]; }
    }
    g_kind = fi->kind;
    g_version = fi->version;
    UIView *v = g_field ? (UIView *)g_field : (UIView *)g_view;
    [host addSubview:v];
}

@implementation NKTextDelegate

- (void)fieldChanged:(UITextField *)tf
{
    field_refresh(tf);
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
    /* Kern what was just typed or pasted (range noted in shouldChangeTextInRange). */
    if (!tv.markedTextRange)
    {
        NSRange r = NSMakeRange(g_edit_loc, g_edit_len);
        if (r.location > tv.textStorage.length) { r = NSMakeRange(0, tv.textStorage.length); }
        apply_kern(tv.textStorage, r);
    }
    native_changed(tv.text);
}

- (BOOL)textView:(UITextView *)tv shouldChangeTextInRange:(NSRange)r replacementText:(NSString *)t
{
    (void)tv;
    g_edit_loc = r.location;
    g_edit_len = t.length;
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
    CGRect r = frame_for(&fi);
    if (!CGRectEqualToRect(v.frame, r))
    {
        v.frame = r;
    }
    if (fi.version != g_version)
    {
        /* JS wrote the value: show it (the caret goes to the end, as in browsers). */
        NSString *text = nsstr(fi.value, fi.len);
        if (g_field) { g_field.attributedText = kerned(text, field_attrs(&fi)); }
        else { g_view.attributedText = kerned(text, text_attrs(&fi)); }
        g_version = fi.version;
    }
    if (g_view && !g_scroll_set)
    {
        /* Start where nanokit's text was scrolled to (it keeps the caret in view from here on). */
        [g_view layoutIfNeeded];
        g_view.contentOffset = CGPointMake(0, fi.scroll_y);
        g_scroll_set = YES;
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
