# AGENTS.md: htmlayout

## Role & Boundaries

`htmlayout` is a standalone C++20 HTML parser, CSS and box layout engine with a C11 wrapper (`htmlayout_c`), consumed by `bro` and external embedders. It parses HTML and CSS, matches selectors, resolves the cascade, and computes positioned layout boxes.

- **Zero external dependencies**: standard C++20 library only.
- **Consumer owns DOM, fonts, and rendering**: callers implement `ElementRef`, `LayoutNode`, and `TextMetrics`. `htmlayout` never owns a DOM (the HTML parser gives a plain tree to build one from), renders pixels, loads fonts, runs animations, or embeds JavaScript.
- **Namespaces**: `htmlayout::html` (HTML parser), `htmlayout::css` (CSS engine), `htmlayout::layout` (layout engine), and `hl_*` symbols in the C11 API (`include/htmlayout/htmlayout_c.h`).

## Build & Test

Requires CMake 3.24+ and a C++20 compiler (GCC 11+, Clang 14+, or MSVC 2022).

```bash
# Linux / macOS (Ninja)
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure

# Windows (MSVC)
cmake -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

Performance work must always use a Release build:

```bash
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --target htmlayout_bench
./tools/ab.sh       # A/B benchmark against a baseline worktree (interleaved, min-of-N)
./tools/parity.sh   # bro-vs-Chromium layout parity check (uses ../broparity)
```

## Formal Verification Gates (Agent Inner Loop)

| If you touched... | Run immediately |
|---|---|
| `src/layout/` (incremental dirty-bit caching, `hitBounds`/`scrollBounds`, block/inline/flex/grid/table) | `cmake --build build-release --target htmlayout_incremental_oracle_test -j4 && ./build-release/tests/htmlayout_incremental_oracle_test` |
| Ecosystem-wide fast formal gate | `../bro/scripts/verify-formal.sh --repo htmlayout` (or `--repo all`) |

## CMake Options & Targets

| Option / Target | Default / Type | Purpose |
|---|---|---|
| `HTMLAYOUT_BUILD_TESTS` | `PROJECT_IS_TOP_LEVEL` | Builds `htmlayout_test`, `htmlayout_html_test`, `htmlayout_incremental_oracle_test`, `htmlayout_c_api_test`, `htmlayout_c_headers_check` |
| `HTMLAYOUT_BUILD_BENCH` | `PROJECT_IS_TOP_LEVEL` | Builds Release-only `htmlayout_bench` |
| `HTMLAYOUT_BUILD_SHARED` | `OFF` | Builds `htmlayout_shared` (`htmlayout::shared`) |
| `HTMLAYOUT_INSTALL` | `PROJECT_IS_TOP_LEVEL` | Installs headers, CMake config, and `htmlayout.pc` |
| `htmlayout` (`htmlayout::htmlayout`) | `INTERFACE` | Aggregates `htmlayout_css`, `htmlayout_layout`, and `htmlayout_c` |
| `htmlayout_css` / `htmlayout_layout` | Static C++20 libs | Core CSS and layout modules (headers rooted at `src/`) |
| `htmlayout_c` (`htmlayout::c`) | Static C11 wrapper | C11 API (`include/htmlayout/htmlayout_c.h`, `src/c_api/htmlayout_c.cpp`) |
| `htmlayout_shared` (`htmlayout::shared`) | Optional `SHARED` lib | Shared C11 library (`OUTPUT_NAME htmlayout`) |
| `htmlayout_test` | Executable (`ctest`) | Main C++20 test suite |
| `htmlayout_html_test` | Executable (`ctest`) | HTML parser against the html5lib and web-platform-tests data in `tests/html` |
| `htmlayout_c_api_test` | Executable (`ctest`) | Strict C11 runtime tests for `htmlayout_c` |
| `htmlayout_c_headers_check` | Static C11 target | Compiles `test_c_headers.c` with `-std=c11 -Wall -Wextra -Werror` |

## Repository Layout

```
include/htmlayout/   Public C11 header (htmlayout_c.h)
src/html/            HTML parser: tokenizer, tree builder, character references (made by scripts/gen-entities.sh)
src/css/             Tokenizer, parser, nesting, selector matcher, cascade, properties, color, transforms, UA sheet
src/layout/          Block, floats, inline, flex, grid, table, multicol, line-clamp, bidi, text geometry, caches
src/c_api/           C11 wrapper implementation (htmlayout_c.cpp)
tests/               htmlayout_test, htmlayout_html_test (browser conformance data in tests/html), htmlayout_incremental_oracle_test, htmlayout_c_api_test, htmlayout_c_headers_check
bench/               Release-only layout benchmark and sampling profiler
examples/            Standalone C11 (c_layout) and C++20 (cpp_layout) examples
tools/               ab.sh, parity.sh
docs/                architecture.md, css-support.md, embedding.md
```

## Load-Bearing Invariants

- **Pass-scoped caches only**: `MeasureCache` and `NodeStyleCache` are strictly scoped to a single synchronous layout pass. That scope is the entire invalidation contract; never extend their lifetime across passes.
- **No global state**: `Cascade` is instance-based and layout is a pure tree walk; multiple instances coexist safely.
- **Safe `TextMetrics` defaults**: optional shaper hooks (`ascent()`, `xHeight()`, `clusterAware()`, `bidiAware()`, `bidiLevels()`) provide defaults; correctness must never assume they are overridden.
- **C11 header cleanliness**: `include/htmlayout/htmlayout_c.h` must compile cleanly under strict C11 with `-Wall -Wextra -Werror` (`htmlayout_c_headers_check`).
- **File size limit**: keep every source and header file strictly under 1,000 lines; decompose modules that grow beyond it.
- **Ecosystem workflow**: edit sibling repos in `../<name>`, never under a consumer's `_deps/<name>-src/`. Ecosystem consumers track `main` via `cmake/bro_deps.cmake` (release tags lock commits via `cmake/bro_lock.cmake`).
