#include "css/depth.h"

#include <cstdlib>
#include <string>
#include <string_view>

namespace htmlayout::css {

namespace {

const std::string* valueOf(const ComputedStyle& style, std::string_view name) {
    const auto it = style.find(name);
    return it == style.end() || it->second.empty() ? nullptr : &it->second;
}

// Set to anything but `initial`.
bool isSet(const ComputedStyle& style, std::string_view name, std::string_view initial) {
    const std::string* v = valueOf(style, name);
    return v && *v != initial;
}

bool overflows(const ComputedStyle& style, std::string_view axis) {
    const std::string* v = valueOf(style, axis);
    if (!v) v = valueOf(style, "overflow");
    return v && *v != "visible";
}

// Row 2 and column 2 left out: what the matrix does to the z = 0 plane.
double planeDeterminant(const Matrix3D& m) {
    const double a = m.m[0], b = m.m[1], g = m.m[3], c = m.m[4], d = m.m[5], h = m.m[7];
    const double e = m.m[12], f = m.m[13], i = m.m[15];
    return a * (d * i - f * h) - c * (b * i - f * g) + e * (b * h - d * g);
}

double determinant(const Matrix3D& t) {
    const auto at = [&t](int row, int col) { return static_cast<double>(t.m[col * 4 + row]); };
    const auto pair = [&at](int r0, int r1, int c0, int c1) { return at(r0, c0) * at(r1, c1) - at(r0, c1) * at(r1, c0); };
    return pair(0, 1, 0, 1) * pair(2, 3, 2, 3) - pair(0, 1, 0, 2) * pair(2, 3, 1, 3) +
           pair(0, 1, 0, 3) * pair(2, 3, 1, 2) + pair(0, 1, 1, 2) * pair(2, 3, 0, 3) -
           pair(0, 1, 1, 3) * pair(2, 3, 0, 2) + pair(0, 1, 2, 3) * pair(2, 3, 0, 1);
}

}  // namespace

bool asksForDepth(const ComputedStyle& style) {
    const std::string* v = valueOf(style, "transform-style");
    return v && *v == "preserve-3d";
}

bool preserves3D(const ComputedStyle& style) {
    if (!asksForDepth(style)) return false;
    if (overflows(style, "overflow-x") || overflows(style, "overflow-y")) return false;
    for (const char* name : {"filter", "backdrop-filter", "clip-path", "mask-image", "mask-border-source"})
        if (isSet(style, name, "none")) return false;
    if (isSet(style, "clip", "auto") || isSet(style, "mix-blend-mode", "normal") || isSet(style, "isolation", "auto") ||
        isSet(style, "content-visibility", "visible"))
        return false;
    if (const std::string* v = valueOf(style, "opacity"); v && std::strtof(v->c_str(), nullptr) < 1.0f) return false;
    if (const std::string* v = valueOf(style, "contain"))
        for (const char* paints : {"paint", "strict", "content"})
            if (v->find(paints) != std::string::npos) return false;
    return true;
}

bool hidesBackface(const ComputedStyle& style) {
    const std::string* v = valueOf(style, "backface-visibility");
    return v && *v == "hidden";
}

bool facesAway(const Matrix3D& m) {
    // The z of the plane's normal as seen: the inverse matrix's third row and
    // column, whose sign is this product's.
    return planeDeterminant(m) * determinant(m) < 0;
}

Matrix3D flattened(const Matrix3D& m) {
    Matrix3D out = m;
    for (int i = 0; i < 4; ++i) out.m[i * 4 + 2] = out.m[8 + i] = 0.0f;
    out.m[10] = 1.0f;
    return out;
}

}  // namespace htmlayout::css
