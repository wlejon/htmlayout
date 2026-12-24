#pragma once
#include <cstddef>
#include <cstdint>

namespace htmlayout::html {

/// A named character reference, without its ampersand. Names that work without
/// a semicolon are in the table twice.
struct Entity {
    const char* name;
    uint32_t first;
    uint32_t second;  // 0 when it is one character
};
extern const Entity kEntities[];
extern const size_t kEntityCount;

}  // namespace htmlayout::html
