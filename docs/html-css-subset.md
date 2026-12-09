# nanokit HTML/CSS subset (v0)

Rule: everything here must render the same in a real browser. Anything not listed is ignored (as a browser ignores unknown CSS) or not supported. Design `app/` UI against this list.

## HTML
- Elements: `div`, `p`, `span`, `button`, `style` (inline stylesheet), text. `html`/`head`/`body` are accepted and transparent. Unknown tags behave as `div`.
- Attributes used: `id`, `class`, `style`. Others are kept but unused.
- Entities: `&amp; &lt; &gt; &quot; &apos; &nbsp; &#N; &#xN;`. Comments and doctype are skipped.
- Whitespace collapses like a browser. Inline `<span>` is text styling only (colour, size, weight), not a layout box, in v0.

## CSS
- Selectors: `tag`, `.class`, `#id`, `*`, compounds (`div.a.b#c`), descendant (` `) and child (`>`) combinators, comma lists, `:hover`, `:active`. Specificity then source order. Inline `style=""` wins.
- Inherited: `color`, `font-size`, `font-weight`, `line-height`, `text-align`. Nothing else inherits.
- Layout is flexbox only (Yoga). `display: block` = column flex container, stretch; no margin collapsing, no floats, no grid, no `position` (v0).
  `display`: `block | flex | none`. `flex-direction`, `flex-wrap`, `flex-grow`, `flex-shrink`, `flex-basis`, `flex` (shorthand), `justify-content`, `align-items`, `align-self`, `gap`/`row-gap`/`column-gap`.
- Box: `width`, `height`, `min-/max-width/height`, `margin*`, `padding*`, `border` (`<width> solid <color>`), `border-width/-color`, `border-radius` (single value), `box-sizing: border-box` is always on (document it in app CSS too!).
- Paint: `background-color`, `color`, `opacity` (later), `overflow`/`overflow-x`/`overflow-y`: `visible | hidden | auto | scroll`.
- Scrolling: `auto` and `scroll` behave the same (overlay scrollbar shown only while scrolling, never takes layout space). A `visible` axis next to a non-visible one computes to `auto`, as in CSS. Children of a scroll container do not shrink (flex-shrink defaults to 0 there, matching what min-size:auto gives in browsers). No rubber-banding on desktop; offsets clamp to [0, content - viewport].
- Text: `font-size`, `font-weight` (normal|bold), `line-height`, `text-align`. One font family for now (bundled), `font-family` ignored.
- Units: `px`, `%`, `rem`, `em`, unitless numbers (flex, line-height), `auto`. Colours: `#rgb #rrggbb #rrggbbaa rgb() rgba()` and a few names. `var()`/custom properties: planned, not v0.
- Built-in UA stylesheet gives `button` default padding/border/background/hover; page CSS overrides it.

## JS
QuickJS-ng on desktop, browser on web. App code uses only: `getElementById, querySelector(All), textContent, classList, style, attributes, addEventListener`, tree building (`createElement, appendChild, insertBefore, removeChild, remove, children, firstElementChild, innerHTML =`), `scrollTop/scrollLeft` and a thin `nanokit.call()` bridge. Full list in [app-guide.md](app-guide.md).
