# htmlayout

[![CI](https://github.com/wlejon/htmlayout/actions/workflows/ci.yml/badge.svg)](https://github.com/wlejon/htmlayout/actions/workflows/ci.yml)
[![CodeQL](https://github.com/wlejon/htmlayout/actions/workflows/codeql.yml/badge.svg)](https://github.com/wlejon/htmlayout/actions/workflows/codeql.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

A standalone C++20 library for HTML parsing, CSS parsing, selector matching, style cascade, and box layout. `htmlayout::html::parse` turns markup into a plain tree by the HTML standard's algorithm. You provide the DOM tree and text measurement; `htmlayout` computes styles and positioned boxes without owning a DOM, renderer, or JavaScript engine.

`htmlayout` is the layout engine of [bro](https://github.com/wlejon/bro) and part of the [bro ecosystem](https://github.com/wlejon/bro/blob/main/docs/ecosystem.md). It has no external dependencies or JavaScript binding, and builds on Windows, Linux, and macOS.

## Quick Start

Implement `ElementRef`, `LayoutNode`, and `TextMetrics` to bridge your DOM and font engine (see [`docs/embedding.md`](docs/embedding.md) for the full interface declarations and [`examples/`](examples/) for runnable C11 and C++20 programs):

```cpp
#include "css/cascade.h"
#include "css/ua_stylesheet.h"
#include "layout/box.h"

using namespace htmlayout::css;
using namespace htmlayout::layout;

Cascade cascade;
cascade.addStylesheet(defaultUserAgentStylesheet(), nullptr, nullptr, Origin::UserAgent);
cascade.addStylesheet(parse("body { display: flex; gap: 12px; }"));

ComputedStyle style = cascade.resolve(element, /*inlineStyle=*/"", &parentStyle);

MyTextMetrics metrics;
layoutTree(rootNode, Viewport{1280.0f, 720.0f}, metrics);
applyOverflowClipping(rootNode);

LayoutNode* hit = hitTest(rootNode, mouseX, mouseY);
```

## Highlights

- **CSS engine (`htmlayout::css`)**: W3C Syntax L3 parser, Selectors 4 (`:is()`, `:where()`, `:has()`, `:not()`), Cascade L5, `@layer`, `@container`, `@media`, `@supports`, `@import`, CSS nesting, `var()`, 260+ CSS properties with shorthand and logical-property expansion, CSS Color 4 (OKLCH, `color-mix()`, `light-dark()`, system colors), and 2D/3D transforms.
- **Shadow DOM & SVG**: `:host`, `:host()`, `:host-context()`, `::slotted()`, `::part()`, scoped stylesheets, and SVG presentation attribute seeding.
- **Layout engines (`htmlayout::layout`)**: Block (margin collapsing, floats), Inline, Flexbox, CSS Grid, Table, Multi-column, `line-clamp` / `-webkit-line-clamp`, `calc()`, `display: contents`, and intrinsic sizing (`min-content`, `max-content`, `fit-content`).
- **Text & interaction**: UAX #9 rule L2 bidi line reordering, shaper-aware caret/selection geometry (`text_geometry.h`), and z-order hit testing with overflow clipping and `pointer-events`.
- **Frame-rate performance**: incremental dirty-flag relayout (`layoutTree()` with `markDirty()` / `markSubtreeDirty()`), pass-scoped `MeasureCache` and `NodeStyleCache`, subject-keyed selector indexing, restyle-scoping hints, and `lastLayoutStats()`.
- **Dual C++20 & C11 API**: links as `htmlayout::htmlayout` (C++20 + C11), `htmlayout::c` (pure-C11 `include/htmlayout/htmlayout_c.h`), or `htmlayout::shared` (`-DHTMLAYOUT_BUILD_SHARED=ON`), with CMake config and `pkg-config` install.

## Building & Testing

Requires a C++20 compiler (MSVC 2022, GCC 11+, or Clang 14+) and CMake 3.24+.

```bash
cmake -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

CTest runs `htmlayout_test` (C++20 suite covering CSS parsing, selectors, cascade, all formatting contexts, bidi, text geometry, hit testing, and incremental relayout), `htmlayout_html_test` (the HTML parser against the html5lib and web-platform-tests data) and `htmlayout_c_api_test` (strict C11 API tests).

To install CMake config files and `htmlayout.pc`:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
cmake --install build --prefix /opt/htmlayout
```

## Architecture

`htmlayout` is split into two C++20 modules (`htmlayout::css` and `htmlayout::layout`) plus the optional C11 wrapper (`htmlayout::c`):

- **Consumer owns the DOM**: you bridge your tree via `ElementRef` and `LayoutNode`; `htmlayout` never allocates DOM nodes.
- **No global state & no rendering**: `Cascade` is instance-based, layout is a pure tree walk producing positioned boxes, and drawing stays in the host.
- **Pass-scoped caching**: shaper memoization, flat style projection, and hit-bounds pruning live inside the library with zero external invalidation contract.

## Documentation

| Document | Contents |
|---|---|
| [CSS & Layout Support](docs/css-support.md) | Full CSS/layout feature matrix, `line-clamp` spec, and current limitations |
| [Embedding & Usage](docs/embedding.md) | CMake/`pkg-config` install, C++ interface walkthrough, incremental relayout, text geometry, benchmarks, and CI |
| [Architecture](docs/architecture.md) | Module layout, cascade/layout pipelines, pass-scoped caches, and instrumentation |
| [Examples](examples/) | Standalone C11 (`c_layout`) and C++20 (`cpp_layout`) programs |

## License

This project is licensed under the [MIT License](LICENSE).
