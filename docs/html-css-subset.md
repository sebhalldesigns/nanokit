# nanokit HTML/CSS subset (v0)

Rule: everything here must render the same in a real browser. Anything not listed is ignored (as a browser ignores unknown CSS) or not supported. Design `app/` UI against this list.

## HTML
- Elements: `div`, `p`, `span`, `button`, `input` (`type="text"` default, `type="password"`), `textarea`, `style` (inline stylesheet), text. `html`/`head`/`body` are accepted and transparent. Unknown tags behave as `div`.
- Attributes used: `id`, `class`, `style`; on `input`/`textarea`: `value` (input's initial value; a textarea's is its text), `placeholder`, `type`, `size` (input width in characters, default 20), `rows`/`cols` (textarea, default 2 x 20). Others are kept but unused.
- Text fields are boxes like any other (padding, border, radius, background, `color`, `font-size`, `font-weight`, `line-height`, width/height/flex). Their size never depends on their value; give them a `width`/`flex` and (textarea) a `height`/`flex`. The text is clipped at the padding box; a textarea wraps and scrolls vertically to keep the caret in view (mouse wheel scrolls it too), an input scrolls horizontally. The placeholder is drawn in the text colour at 45 % opacity. Textarea content is raw text (entities are not decoded; a leading newline is dropped). Unlike browsers, fields inherit `font-size`/`color` like any element; the UA stylesheet sets black text on white.
- Entities: `&amp; &lt; &gt; &quot; &apos; &nbsp; &#N; &#xN;`. Comments and doctype are skipped.
- Whitespace collapses like a browser. Inline `<span>` is text styling only (colour, size, weight), not a layout box, in v0.

## CSS
- Selectors: `tag`, `.class`, `#id`, `*`, compounds (`div.a.b#c`), descendant (` `) and child (`>`) combinators, comma lists, `:hover`, `:active`, `:focus` (the focused text field only; no `:focus-within`). Specificity then source order. Inline `style=""` wins.
- Inherited: `color`, `font-family`, `font-size`, `font-weight`, `letter-spacing`, `line-height`, `text-align`, `white-space`. Nothing else inherits.
- Layout is flexbox only (Yoga). `display: block` = column flex container, stretch; no margin collapsing, no floats, no grid, no `position` (v0).
  `display`: `block | flex | none`. `flex-direction`, `flex-wrap`, `flex-grow`, `flex-shrink`, `flex-basis`, `flex` (shorthand), `justify-content`, `align-items`, `align-self`, `gap`/`row-gap`/`column-gap`.
- Box: `width`, `height`, `min-/max-width/height`, `margin*` (negative values work, in px, % or em: a child of a padded box with `margin: 0 -20px` bleeds to the box edges; see `examples/pages/bleed.html`), `padding*`, `border` (`<width> solid <color>`), `border-width/-color`, `border-radius` (single value), `box-sizing: border-box` is always on (document it in app CSS too!).
- Paint: `background-color`, `color`, `opacity` (later), `overflow`/`overflow-x`/`overflow-y`: `visible | hidden | auto | scroll`.
- Scrolling: `auto` and `scroll` behave the same (overlay scrollbar shown only while scrolling, never takes layout space). A `visible` axis next to a non-visible one computes to `auto`, as in CSS. Children of a scroll container do not shrink (flex-shrink defaults to 0 there, matching what min-size:auto gives in browsers). No rubber-banding on desktop; offsets clamp to [0, content - viewport].
- Text: `font-size`, `font-weight`, `font-family`, `line-height`, `letter-spacing`, `text-align`.
- `letter-spacing`: `normal` or a length in `px`/`em`/`rem` (negative allowed). `em` is the element's own font-size and children inherit the computed px, as in CSS. Fractional values work (e.g. `-0.036em` on 56px = -2px, `-0.01em` on 17px = -0.17px per glyph). Applies between glyphs, not after the last one. Also in text fields.
- `white-space: normal | nowrap` (inherited). `nowrap` keeps the text on one line. `text-overflow: clip | ellipsis` (not inherited): with `ellipsis` a line wider than its box is cut and ends in "…" (write `overflow:hidden` too, as browsers need it; nanokit ellipsizes regardless). The box must be narrower than the text for this to show: give it a width or `flex:1` (a text beside other items shrinks, e.g. a title next to a time).
- `-webkit-line-clamp: N` / `line-clamp: N` (or `none`): at most N lines, the box is N lines tall, and the last line is cut with "…" when the text goes on. Browsers need `display:-webkit-box; -webkit-box-orient:vertical; overflow:hidden` as well; write them for the web build, nanokit ignores the first two (they are unknown values) and needs only the clamp.
- Fonts (all bundled, no runtime file access): Inter 4.1 in weights 300/400/500/600/700 and Inter Display (the large optical size) in the same five. `font-weight` takes `normal` (400), `bold` (700) or a number 100..900, snapped to the nearest bundled weight (<350 -> 300, <450 -> 400, <550 -> 500, <650 -> 600, else 700). Inter Display is used automatically from `font-size: 28px` up; `font-family: "Inter Display"` forces it at any size and `font-family: "Inter Text"` forces the text cut at any size. `font-family` is a comma list; the first bundled name wins and `Inter`, `sans-serif`, `system-ui` etc. mean the automatic choice.
- Digits are tabular (every digit and math sign has the same width) and `a` is single-storey (`cv11`): both are frozen into the bundled fonts (`tools/fonts/build_fonts.py`), as nanokit does no OpenType shaping. Latin only (Basic Latin, Latin-1, Latin Extended-A, common punctuation, arrows, currency); other scripts draw nothing.
- Units: `px`, `%`, `rem`, `em`, unitless numbers (flex, line-height), `auto`. Colours: `#rgb #rrggbb #rrggbbaa rgb() rgba()` and a few names. `var()`/custom properties: planned, not v0.
- `@media`: width breakpoints only, `@media (min-width: 600px) { ... }`, `(max-width: 899px)`, or both joined with `and` (optionally after `screen`/`all`/`only screen`). Lengths in `px`; the width is the window width in px (points on iOS) and the rules are re-evaluated when it changes, e.g. on live resize or rotation (the page is restyled and re-laid-out only when a breakpoint is crossed). Rules of a non-matching or unsupported query (`prefers-color-scheme`, `orientation`, `or`, comma lists, em units) are dropped. No nested at-rules. Other at-rules (`@font-face`, `@keyframes`, ...) are skipped.
- Built-in UA stylesheet gives `button` default padding/border/background/hover; page CSS overrides it.

## Icons (Phosphor)
Phosphor Light and Phosphor Fill (MIT) are bundled as two more font families, `font-family: "Phosphor"` (Light; also `"Phosphor Light"`) and `"Phosphor Fill"`. An element whose text is exactly an icon name draws that icon at its `font-size` in its `color`:
```css
.ph{font-family:"Phosphor";font-size:20px;line-height:1}      /* Light */
.ph-fill{font-family:"Phosphor Fill"}
```
```html
<span class="ph">caret-right</span>   <div class="ph ph-fill">heart</div>   <span class="ph">&#xe13a;</span>
```
- Names are Phosphor's (phosphoricons.com), e.g. `house`, `caret-right`, `magnifying-glass`, `dots-three`. The web fonts also accept the ligature spelling with the weight suffix (`caret-right-light`, `heart-fill`); nanokit accepts both, so markup written with the suffix renders the same in a browser that loads the Phosphor web fonts. A raw character reference (`&#xe13a;`) works too. The glyph box is 1em square: set `line-height:1` and a `font-size` equal to the icon size. Any `font-weight` maps to the one weight.
- The name has to be the whole text of the element (surrounding blanks are ignored); extra words make it ordinary text, which draws nothing in the icon fonts. An unknown name draws nothing.
- Only a curated set (~370 icons, ~190 KB) is bundled, not all 1530 (~860 KB): `tools/fonts/icons-list.txt`. To add icons, append their names and run `tools/fonts/build_icons.py` (see its header; it takes a checkout of phosphor-icons/web v2.1.2 and rewrites `thirdparty/phosphor/`). The same markup in a browser needs the full web fonts.

## JS
QuickJS-ng on desktop, browser on web. App code uses only: `getElementById, querySelector(All), textContent, classList, style, attributes, addEventListener`, text fields (`value`, `focus()`, `blur()`, `document.activeElement`, events `input change focus blur keydown`), tree building (`createElement, appendChild, insertBefore, removeChild, remove, children, firstElementChild, innerHTML =`), `scrollTop/scrollLeft` and a thin `nanokit.call()` bridge. Full list in [app-guide.md](app-guide.md).
