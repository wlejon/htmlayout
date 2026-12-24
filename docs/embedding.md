# Embedding htmlayout

`htmlayout` has zero external library dependencies and ships both a C++20 API (`src/css/`, `src/layout/`) and a pure-C11 API (`include/htmlayout/htmlayout_c.h`).

## Installing

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DHTMLAYOUT_BUILD_TESTS=OFF -DHTMLAYOUT_BUILD_BENCH=OFF
cmake --build build -j 4
cmake --install build --prefix /opt/htmlayout
```

| CMake Option | Default | Purpose |
|---|---|---|
| `HTMLAYOUT_BUILD_TESTS` | `ON` (top-level) | Build test executables (`htmlayout_test`, `htmlayout_html_test`, `htmlayout_c_api_test`, `htmlayout_c_headers_check`) |
| `HTMLAYOUT_BUILD_BENCH` | `ON` (top-level) | Build benchmark executable (`htmlayout_bench`) |
| `HTMLAYOUT_BUILD_SHARED` | `OFF` | Build shared C11 library (`htmlayout::shared`) |
| `HTMLAYOUT_INSTALL` | `ON` (top-level) | Install headers, libraries, `htmlayoutConfig.cmake`, and `htmlayout.pc` |

| Exported Target | Description |
|---|---|
| `htmlayout::c` | Pure-C11 DOM, cascade, and layout wrapper (`htmlayout/htmlayout_c.h`) |
| `htmlayout::htmlayout` | Full C++20 + C11 interface (`htmlayout_html` + `htmlayout_css` + `htmlayout_layout` + `htmlayout_c`) |
| `htmlayout::shared` | Shared library exposing the C11 API (when `-DHTMLAYOUT_BUILD_SHARED=ON`) |

## Consuming via CMake (`find_package`)

### C11 / FFI Consumers (`htmlayout::c` or `htmlayout::shared`)

```cmake
find_package(htmlayout CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE htmlayout::c)
```

Include `"htmlayout/htmlayout_c.h"` from C11, C++, Rust `bindgen`, Zig `@cImport`, Go `cgo`, etc.

### C++20 Consumers (`htmlayout::htmlayout`)

```cmake
find_package(htmlayout CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE htmlayout::htmlayout)
target_compile_features(my_app PRIVATE cxx_std_20)
```

Include headers as `#include "css/cascade.h"`, `#include "css/ua_stylesheet.h"`, `#include "layout/box.h"`.

## Consuming via `pkg-config`

`htmlayout.pc` uses relocatable `${pcfiledir}` paths:

```bash
cc -std=c11 main.c $(PKG_CONFIG_PATH=/opt/htmlayout/lib/pkgconfig pkg-config --cflags --libs htmlayout) -o app
```

When statically linking from C on Linux/macOS, also link the C++ standard library (`pkg-config --static --libs htmlayout`).

## Standalone Examples

- [examples/c_layout](../examples/c_layout/): pure-C11 DOM, stylesheet, flexbox layout, and hit testing
- [examples/cpp_layout](../examples/cpp_layout/): C++20 cascade and CSS grid layout

---

## C++20 Usage Walkthrough

`htmlayout` operates on abstract interfaces that bridge your DOM and font system.

### 1. Implement the interfaces

```cpp
#include "css/selector.h"   // ElementRef
#include "layout/box.h"     // LayoutNode, TextMetrics

// Bridge your DOM for CSS matching. All string accessors return std::string_view
// and children() returns a std::span; the consumer owns the backing storage.
class MyElement : public htmlayout::css::ElementRef {
    std::string_view tagName() const override;
    std::string_view id() const override;
    std::string_view className() const override;
    std::string_view getAttribute(std::string_view name) const override;
    bool hasAttribute(std::string_view name) const override;
    ElementRef* parent() const override;
    std::span<ElementRef* const> children() const override;
    int childIndex() const override;
    int childIndexOfType() const override;
    int siblingCount() const override;
    int siblingCountOfType() const override;
    // Optional state/structure hooks (all have default impls):
    //   isHovered(), isFocused(), isActive(),
    //   isLink(), isVisited(), isFocusWithin(), isFocusVisible(),
    //   isChecked(), isDisabled(), isEnabled(), isRequired(), isOptional(),
    //   isReadOnly(), isReadWrite(), isPlaceholderShown(), isIndeterminate(), isTarget(),
    //   scope(), shadowRoot(), assignedSlot(), partName(), isDefined(),
    //   containerType(), containerName(), containerInlineSize(), containerBlockSize()
};

// Bridge your DOM for layout
class MyLayoutNode : public htmlayout::layout::LayoutNode {
    std::string_view tagName() const override;
    bool isTextNode() const override;
    std::string_view textContent() const override;
    LayoutNode* parent() const override;
    std::span<LayoutNode* const> children() const override;
    const htmlayout::css::ComputedStyle& computedStyle() const override;
    // Optional (all have default impls):
    //   attribute() (presentational HTML attrs like colspan/rowspan/width/height/align),
    //   intrinsicSize() (replaced elements like <input>, <textarea>, <select>),
    //   scrollLeftPx() / scrollTopPx() (for scrollable containers in hit testing),
    //   pseudoBefore() / pseudoAfter() (consumer-synthesized ::before / ::after boxes)
    // After layout, read results from the `box` field; the engine also sets
    // availableHeight / viewportHeight on each node during layout.
};

// Provide text measurement from your font engine
class MyTextMetrics : public htmlayout::layout::TextMetrics {
    float measureWidth(std::string_view text, std::string_view fontFamily,
                       float fontSize, std::string_view fontWeight) override;
    float lineHeight(std::string_view fontFamily, float fontSize,
                     std::string_view fontWeight) override;
    // Optional (all have default impls, so the two pure virtuals above are
    // enough to get running):
    //   ascent() / xHeight() / naturalHeight(): exact font metrics for
    //     baseline alignment, vertical-align: middle, and text-run rects
    //     (defaults approximate 0.8em / 0.5em / lineHeight)
    //   caretXAtOffset() / offsetAtCaretX() / clusterRangeAt() + clusterAware():
    //     answer caret queries from the shaper's cluster map instead of prefix
    //     widths, which makes carets accurate across kerning pairs,
    //     ligatures, and Indic syllables
    //   bidiLevels() + bidiAware(): UAX #9 character levels (e.g. from ICU);
    //     without them the engine reorders boxes but not characters
};
```

### Parsing HTML

`htmlayout::html` turns markup into a plain tree to build your DOM from. It follows the HTML standard's parsing algorithm, so broken markup gives the tree a browser gives it.

```cpp
#include "html/parser.h"

const htmlayout::html::Tree tree = htmlayout::html::parse("<p>One<p>Two");
for (auto* n = tree.root->firstChild; n; n = n->next) { /* doctype, comments, <html> */ }

// element.innerHTML = markup: what it means depends on the element.
const auto rows = htmlayout::html::parseFragment("<tr><td>a", {.name = "tbody"});
```

Names are as the DOM has them (`foreignObject`, `viewBox`), with `Node::ns` telling HTML, SVG and MathML apart. A `<template>`'s contents are in `Node::content`, not among its children. The `Tree` owns every node. Input is UTF-8.

### 2. Parse CSS and resolve styles

```cpp
using namespace htmlayout::css;

Cascade cascade;
cascade.addStylesheet(defaultUserAgentStylesheet(), nullptr, nullptr, Origin::UserAgent);
cascade.addStylesheet(parse(yourCSS));

// For Shadow DOM scoped styles:
cascade.addStylesheet(parse(shadowCSS), shadowRootPtr);

// Resolve computed style per element
ComputedStyle style = cascade.resolve(element, inlineStyleStr, &parentStyle);
```

### 3. Run layout

```cpp
using namespace htmlayout::layout;

MyTextMetrics metrics;
layoutTree(rootNode, viewportWidth, metrics);
// Or, with explicit viewport for proper vw/vh resolution:
//   layoutTree(rootNode, Viewport{w, h}, metrics);

// Optionally clip subtrees of overflow:hidden/scroll/auto nodes to their content+padding box:
applyOverflowClipping(rootNode);

// Each node's `box` field now contains positioned results:
// box.contentRect:   {x, y, width, height}
// box.margin, box.padding, box.border: edge sizes
// box.naturalHeight: pre-clamp content height (scroll extent)
// box.naturalWidth:  how far content reaches right of the content box:
//                    in-flow margin boxes, unclipped descendants, and abspos
//                    boxes whose containing block is inside (scroll extent)
// box.textTruncated: true if text-overflow:ellipsis truncated this node, or
//                    line-clamp cut lines off this block container
// box.clampHidden:   past a line-clamp container's clamp point: laid out, but
//                    skip painting it (and its subtree); hitTest already does
// box.textRuns:      placed run geometry for text nodes (line-clamp has
//                    already dropped clamped runs and added the ellipsis)
```

### 4. Hit testing

```cpp
LayoutNode* hit = hitTest(rootNode, mouseX, mouseY);
```

### 5. Incremental relayout

`layoutTree()` is incremental by default: only dirty chains and nodes whose available space changed are recomputed.

```cpp
// Skip the pass entirely when no changed property can move a box:
if (needsRelayout({"color", "background-color"})) {
    markDirty(changedNode);            // or markSubtreeDirty() for a whole branch
    layoutTree(rootNode, viewportWidth, metrics);
}

const LayoutStats& s = lastLayoutStats();   // laidOut / reused / visits, per-pass ms
```

### 6. Text geometry (caret and selection)

```cpp
#include "layout/text_geometry.h"

TextHit hit = hitTestText(rootNode, mouseX, mouseY, metrics);

float cx, cy, ch;
if (getCaretRect(rootNode, textNode, srcOffset, metrics, cx, cy, ch)) { /* draw caret */ }

auto rects = getSelectionRects(rootNode, startNode, startOff, endNode, endOff, metrics);
```

---

## Benchmarks, Parity & CI

Build benchmarks in Release (timing a Debug build measures debug iterators rather than layout):

```bash
cmake -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --config Release --target htmlayout_bench
```

- `tools/ab.sh` runs a baseline and the working tree interleaved (min-of-N, in a detached git worktree).
- `tools/parity.sh` builds `bro` against both and diffs against Chromium through [broparity](https://github.com/wlejon/broparity).

GitHub Actions workflows:
- **[CI](../.github/workflows/ci.yml)**: runs on `pull_request` and `workflow_dispatch`; builds and runs `ctest` across Linux/GCC, Linux/Clang, Windows/MSVC, and macOS/arm64 (Debug builds).
- **Coverage** (in `ci.yml`): builds with `--coverage` and reports line/branch coverage for `include/` and `src/` with `gcovr` (excluding tests), uploading the HTML report as an artifact.
- **[CodeQL](../.github/workflows/codeql.yml)**: `security-extended` static analysis on `pull_request`, weekly schedule, and `workflow_dispatch`.
- **[Dependabot](../.github/dependabot.yml)**: weekly updates for pinned GitHub Actions.
