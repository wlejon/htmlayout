# CSS & Layout Support

Detailed feature matrix and current limitations for `htmlayout::css` and `htmlayout::layout`.

## CSS Engine (`htmlayout::css`)

### Syntax, Selectors & Cascade

- **Tokenizer & parser**: W3C-compliant tokenizer and parser (CSS Syntax Module Level 3).
- **Selectors**: type, class, ID, universal, and attribute (`[x]`, `[x=y]`, `[x~=y]`, `[x|=y]`, `[x^=y]`, `[x$=y]`, `[x*=y]`, with `i` case-insensitive flag).
- **Combinators**: descendant, child (`>`), adjacent sibling (`+`), and general sibling (`~`).
- **Structural pseudo-classes**: `:root`, `:empty`, `:first-child`, `:last-child`, `:only-child`, `:first-of-type`, `:last-of-type`, `:only-of-type`, `:nth-child(an+b)`, `:nth-last-child`, `:nth-of-type`, `:nth-last-of-type`.
- **Logical pseudo-classes**: `:not()`, `:is()`, `:where()`, `:has()`.
- **UI/state pseudo-classes**: `:hover`, `:focus`, `:focus-within`, `:focus-visible`, `:active`, `:link`, `:visited`, `:any-link`, `:target`, `:checked`, `:disabled`, `:enabled`, `:required`, `:optional`, `:read-only`, `:read-write`, `:placeholder-shown`, `:indeterminate`, `:defined`.
- **Pseudo-elements**: `::before`, `::after`, `::placeholder`, `::selection`, `::slotted()`, `::part()`, `::view-transition`, and `::view-transition-group()`, `-image-pair()`, `-old()`, `-new()` by name (`*` for any) and class, with `:only-child`, `:first-child` and `:last-child` after them (`Cascade::resolvePseudo("view-transition-old(name class)", ...)`). `:active-view-transition` and `:active-view-transition-type()` ask the `ElementRef`.
- **Cascade**: full Cascade Level 5 resolution with specificity, source order, `!important`, and inheritance.
- **Built-in UA stylesheet**: default user-agent stylesheet via `defaultUserAgentStylesheet()`.
- **User style** (`Cascade::setUserStyle`, `css/user_style.h`): reader overrides applied after the page cascade (changes bump `Cascade::generation()`):
  - Font scaling (applied once on absolute sizes; `em`/`%` compute against the scaled parent), minimum font size, and a preferred font family prepended ahead of the page's (monospace keeps its own).
  - Minimum floors for line height, letter spacing, word spacing, and paragraph spacing.
  - Forced colors palette replacing `color`, painted backgrounds, borders, outlines, decorations, and caret colors while dropping gradients and shadows; inherited `forced-color-adjust: none` opts an element out.
  - Canvas root background (`UserStyle::canvasRoot`, set false when compositing over another document) and `UserStyle::accent` (sets `accent-color` when `auto` and drives `AccentColor`/`AccentColorText`).
- **Origins** (`Origin`): user-agent, user and author sheets in CSS Cascade 5's order. A user sheet's normal declarations lose to the page's and its `!important` ones beat the page's `!important` (inline included); UA and user sheets reach into shadow trees, and an author `revert` rolls back to them.
- **Shadow DOM & web components**: `:host`, `:host()`, `:host-context()`, `::slotted()`, `::part()`, and scoped stylesheets.

### At-Rules & CSS Nesting

- **`@layer`**: cascade layers with spec-compliant priority ordering (including `!important` reversal).
- **`@container`**: container queries with named containers and size containment, `style()` and `scroll-state()` (`stuck`, `snapped`, `scrollable`, `scrolled`; the consumer answers for them through `ElementRef::computedStyleValue`, see `kScrollStatePrefix`).
- **`@scope`**: with a root and a limit, and proximity in the cascade.
- **`@property`**: syntax, inheritance and initial value; also `Cascade::registerProperty`.
- **`@function`**: custom functions with defaults and local custom properties.
- **`@media`**: media query evaluation (`min/max-width`, `min/max-height`, `orientation`, `resolution`, `prefers-color-scheme`, `prefers-reduced-motion`, `prefers-contrast`, `forced-colors`, `prefers-reduced-transparency`, range syntax, logical `or`), each against the consumer's `MediaContext`.
- **`@supports`**: feature queries.
- **Checked declarations** (`css/check.h`): the parser marks a declaration whose property is unknown, or whose value the property cannot take (keywords, colours and lengths are checked; the rest passes). One with such a value takes no part in the cascade. `Cascade::setProblemSink` is told of each, with its sheet (`Stylesheet::file`) and line.
- **Where a value comes from**: `Cascade::explain` gives every declaration bearing on an element's property, the winner first, each with its file, line, selector, specificity, layer and what it lost by.
- **`@import`**: resolution via consumer-provided callback, including media and layer qualifiers.
- **CSS nesting**:
  - Nested style rules with `&` anywhere (including `&.x` and `.a &`), relative nested selectors (`> .c`, `.c`), and selector lists at every level.
  - Nested `@media`, `@supports`, `@container`, and `@layer` (block and statement forms; nested layer names qualify as `outer.inner`).
  - `@media` inside `@container` and `@container` inside `@media`.
  - Top-level `&` matches as `:scope` (the root element), and declarations may be interleaved with nested rules.
  - Desugared into flat rules at parse time (see `src/css/nesting.cpp` for the specificity caveat).
  - **Flat `Stylesheet` caveat**: an `@container` inside an `@layer` (or vice versa), or two nested container queries, cannot be expressed in the flat representation and those inner rules are dropped.

### Properties, Values, Colors & Transforms

- **Properties & shorthand expansion (260+ properties)**: `margin`, `padding`, `border`, `flex`, `grid`, `font`, `container`, `background`, and more.
  - Supports multi-layer `background` with `position / size` slash syntax.
  - Supports `border-image` with `source slice / width / outset repeat` slash syntax; `border-image-*` longhands are registered with spec initial values (rendering the nine-slice is the consumer's job).
- **Custom properties**: CSS Variables (`var()`) with fallback and inheritance, substituted before shorthand expansion.
- **Value functions**: `if()`, typed `attr()`, `sibling-index()`, `sibling-count()`, `random()`, `progress()`, and in every calculation `round()`, `mod()`, `rem()`, `abs()`, `sign()`, the trigonometric functions, `pow()`, `sqrt()`, `hypot()`, `log()`, `exp()`.
- **`zoom`**: lengths of the computed values are scaled by the zooms of the element and its ancestors (`totalZoom`).
- **Colors**:
  - Named colors, hex, `rgb()`/`rgba()`, `hsl()`/`hsla()`, `hwb()`, `lab()`, `lch()`, `oklab()`, `oklch()`.
  - `color()` for sRGB, Display P3, A98 RGB, ProPhoto RGB, Rec.2020, and XYZ spaces, plus `color-mix()` in any of those spaces with hue interpolation methods.
  - Supports `none` components, CSS Color 4 space/slash syntax, `calc()`/`min()`/`max()`/`clamp()`/`abs()`/`sign()` inside components, and relative color syntax (`rgb(from <color> r g calc(b / 2))` across every function).
  - `light-dark()` and CSS Color 4 system colors (`Canvas`, `CanvasText`, `ButtonFace`, `Field`, `Highlight`, `AccentColor`, `Mark`, plus §6.2.1 deprecated aliases) resolve against `ColorContext::scheme` (`usedColorScheme()` derives it from `color-scheme` and the preferred scheme).
  - Out-of-gamut colors are gamut-mapped into sRGB using the CSS Color 4 OKLCH chroma-reduction algorithm.
- **Transforms**: `transform` and `transform-origin` parsed into a 2D affine matrix or 4×4 matrix (3D functions: `translate3d`, `translateZ`, `scale3d`, `scaleZ`, `rotateX`/`Y`/`Z`, `rotate3d`, `perspective`, `matrix3d`) for consumer-side rendering.
- **SVG presentation properties**: `fill`, `stroke*`, `clip-path`, `paint-order`, `marker-*`, `text-anchor`, `dominant-baseline`, `stop-color`, etc. are settable via CSS and seeded from the matching presentation attribute as the lowest-priority declaration. `direction` and `unicode-bidi` are seeded only on SVG text content elements.
- **Masks**: `mask-image`, `mask-size`, `mask-position`, `mask-repeat` (not inherited), their `-webkit-` names, and the `mask` / `-webkit-mask` shorthands, read as `background`'s layers are; `mask` itself keeps its value, an SVG element's `url(#id)` reference, which sets no `mask-image`. Painting the mask is the consumer's.
- **Scroll insets**: `scroll-padding-*` and `scroll-margin-*` with their box shorthands, for the consumer's scroll-into-view.
- **Restyle-scoping hints**: `usesHoverPseudo()`, `hoverCanAffect()`, `hoverInvalidatesDescendants()`, `hoverAffectsSiblings()`, `classAffectsDescendants()`, `hasPseudoElementRules()`, `usesContainerQueries()`, and `usesForcedInherit()` let consumers skip work a change cannot reach.

## Layout Engine (`htmlayout::layout`)

### Formatting Contexts

- **Block formatting context**: vertical flow, margin collapsing, floats (`left`, `right`, `clear`).
- **Inline formatting context**: line wrapping, text alignment (`left`, `right`, `center`, `justify`), `text-overflow: ellipsis`, `overflow-wrap`, `word-break`, `white-space`, `text-indent`, `letter-spacing`, `word-spacing`.
- **Breaks inside words**: `hyphens` (`auto` divides English by TeX's patterns, some forty other languages by which consonants may begin a syllable, and the rest only at soft hyphens), `hyphenate-character`, `hyphenate-limit-chars`, `line-break`, `word-break: keep-all | auto-phrase`, zero width spaces.
- **Parts of a block's text**: `::first-letter` (in flow, floated or with `initial-letter`) and `::first-line`, whose styles the consumer supplies through `LayoutNode::partStyle`; `hanging-punctuation`; room for `text-emphasis` marks.
- **Flexbox**: `flex-direction`, `flex-wrap`, `justify-content`, `align-items`, `align-content`, baseline alignment, grow/shrink, `gap`, `order`.
- **CSS Grid**: templates with `fr` units and `minmax()`, `grid-template-areas`, `span N`, 1-based line placement, `grid-auto-flow`, `grid-auto-columns`/`rows`, auto-placement, `gap`, `justify-items`, `align-items`, `justify-self`, `align-self`.
- **Table layout**: `table-row`, `table-cell`, `table-caption`, one- or two-value `border-spacing`, `border-collapse`, `rowspan`, `colspan`, `caption-side`, `vertical-align`.
- **Multi-column layout**: `column-count`, `column-width`, `column-gap`, `column-span: all`, `break-before`/`break-after`/`break-inside` (`avoid` too), `orphans` and `widows`. A block of lines with borders, padding or a background is divided over the columns: `LayoutBox::fragments` has its part in each, and `box-decoration-break: clone` gives every part its own edges. A block that holds blocks is not divided.

### Sizing, Positioning & Interaction

- **Length units**: `px`, `em`, `%`, `vw`, `vh`, `vi`, `vb`, `vmin`, `vmax` and their `s`, `l` and `d` forms (`dvh`: the one viewport there is), `rem`, `ch`, `ex`, `pt`, `cm`, `mm`, `Q`, `in`, `pc`, in any letter case. `lh`, `rlh`, `cap`, `rcap`, `ic`, `ric`, `rex`, `rch` and the container's `cqw`, `cqh`, `cqi`, `cqb`, `cqmin`, `cqmax` take the element, its container and its font to know: a consumer puts them in px when it computes a style (`rewriteUnits()` in css/units.h); where one does not, they go by a font's usual proportions and the viewport.
- **`calc()`**: basic math (`+`, `-`, `*`, `/`) with nested parentheses.
- **Intrinsic sizing**: `min-content`, `max-content`, `fit-content`, and `calc-size()` over any of them or `auto`.
- **Replaced elements**: an element with a natural size and ratio keeps the ratio under `min-`/`max-width` and `-height` (CSS 2.1 §10.4) in block, inline, flex, grid and absolute layout alike.
- **Display & positioning**: `display: contents` (children promoted into parent formatting context), `position: relative`, `absolute`, `fixed`, `sticky` (in flow; the host clamps it as it scrolls), and stacking contexts from `z-index`, `position`, `opacity`, `transform`, `filter`, and `isolation`.
- **Anchor positioning**: `anchor-name`, `anchor-scope`, `position-anchor`, `anchor()` and `anchor-size()` (with fallbacks, inside `calc()`), `position-area`, `anchor-center`, `position-try-fallbacks` (`flip-block`, `flip-inline`, `flip-start`, `@position-try` rules, areas), `position-try-order` and `position-visibility`. The host supplies implicit anchors, `@position-try` rules and scroll offsets through `LayoutNode`; after a scroll `followAnchor()` moves a held box without a layout.
- **Bidirectional text**: per-line reordering (UAX #9 rule L2) across inline element boundaries, `direction`/`unicode-bidi` isolates, and RTL-aware caret and selection geometry. Character-level resolution comes from the consumer's `TextMetrics::bidiLevels()`; without it, whole boxes are still reordered by their declared `direction`.
- **Hit testing**: z-order, overflow clipping, and `pointer-events`.
- **Text geometry queries**: caret rect, selection rectangles, and text-node hit testing for editor/selection UIs. Caret positions come from the consumer's shaper cluster map when provided, so ligatures and kerning land accurately.
- **Incremental relayout**: dirty-flag relayout reusing untouched subtrees, with per-pass statistics via `lastLayoutStats()`.

## `line-clamp` Specification

`htmlayout` supports both the standard `line-clamp` shorthand and legacy `-webkit-line-clamp`:

- **Syntax & longhands**:
  - `line-clamp`: `none | auto | [<integer> || <block-ellipsis>] -webkit-legacy?`, expanding to `max-lines`, `block-ellipsis` (`auto`, `no-ellipsis`, or a `<string>`, inherited), and `continue`.
  - Layout reads the longhands directly: a box clamps when `continue` is `collapse` (or `discard` / `-webkit-legacy`) and `max-lines` is an integer.
  - Legacy `-webkit-line-clamp` works on `display: -webkit-box; -webkit-box-orient: vertical` as well as its inline-level counterpart `-webkit-inline-box` (laid out as an inline-block).
- **Applies to**: both blocks and inline-blocks.
- **Line counting & truncation**:
  - Lines are counted through in-flow block descendants in the same formatting context.
  - The box's `auto` height ends after the *N*th line.
  - Text past the clamp point is removed from placed `textRuns`; element boxes past it are flagged `box.clampHidden` (and skipped by `hitTest`).
- **Ellipsis placement**:
  - Placed at the last kept line's inline end (right in `ltr`, left in `rtl`), truncating from that edge in visual order (matching Chromium).
  - Text runs are cut from the side facing the inline-end edge.
  - Atomic inlines are kept whole when the ellipsis fits after them, and flagged `clampHidden` when it does not.
  - Drawn through `textRuns`: appended to the cut run, or emitted as a standalone run in a text node when placed after an atomic inline or beside a run running against the line's direction.

## Current Limitations

- **Positioning**: `position: sticky` stays in flow in layout; the scroll-time clamp is the host's (`LayoutNode::stickyOffsetPx()`, which hit testing adds).
- **At-rules**: `@font-face` and `@keyframes` are parsed and exposed on `Cascade` (`Cascade::fontFaces()` / `Cascade::keyframes()`) for the consumer to act on, but the engine does no font loading or animation. The body of an `@function` takes no nested at-rules.
- **Animations & transitions**: parsed, not executed; transitions and animations produce no time-varying values.
- **Bidirectional text**: the engine reorders each line (rule L2) and honors `direction` isolates, but does not implement the UAX #9 W/N rules that assign character levels. Supply them from ICU (or equivalent) via `TextMetrics::bidiLevels()` / `bidiAware()`; the default reports one uniform level, reordering boxes but not characters inside a mixed-direction run.
- **Color**: colors resolve to 8-bit sRGB (wide-gamut colors are gamut-mapped, not preserved). `light-dark()` is resolved by the consumer's `tryParseColor()` call using each element's used color scheme in `ColorContext`; the cascade leaves the function in the computed value.
- **Generated content**: `::before` / `::after` boxes participate in layout via consumer-supplied pseudo nodes (`LayoutNode::pseudoBefore()` / `pseudoAfter()`); `content:` string literals, CSS counters, and list-style markers are not synthesized by the engine.
- **Logical properties**: `margin-inline-*`, `padding-inline-*`, `inset-inline-*`, etc. expand to physical properties assuming `writing-mode: horizontal-tb` and `direction: ltr`.
- **Grid**: `subgrid` is not implemented.
- **Filters & effects**: `filter`, `backdrop-filter`, and `will-change` are not honored beyond stacking-context effects.
- **Writing modes**: `writing-mode: vertical-*` is parsed, but layout is `horizontal-tb` only.
