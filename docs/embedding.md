# Embedding htmlayout

`htmlayout` has zero external library dependencies and ships both a C++20 API (`src/css/`, `src/layout/`) and a pure-C11 API (`include/htmlayout/htmlayout_c.h`).

## Installing

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DHTMLAYOUT_BUILD_TESTS=OFF -DHTMLAYOUT_BUILD_BENCH=OFF
cmake --build build -j 4
cmake --install build --prefix /opt/htmlayout
```

CMake options:
- `HTMLAYOUT_BUILD_TESTS` (default `ON` when top-level): build test executables.
- `HTMLAYOUT_BUILD_BENCH` (default `ON` when top-level): build benchmark executable.
- `HTMLAYOUT_BUILD_SHARED` (default `OFF`): also build a shared library (`htmlayout::shared`) exposing the C11 API.
- `HTMLAYOUT_INSTALL` (default `ON` when top-level): install headers, libraries, `htmlayoutConfig.cmake`, and `htmlayout.pc`.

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

- [examples/c_layout](../examples/c_layout/) — pure-C11 DOM, stylesheet, flexbox layout, and hit testing
- [examples/cpp_layout](../examples/cpp_layout/) — C++20 cascade + CSS grid layout
