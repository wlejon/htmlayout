#include "layout/hit_3d.h"

#include "css/depth.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace htmlayout::layout {

namespace {

// The node's whole transform list: translate, rotate, scale, the offset-path's,
// transform. Empty or "none" for none.
std::string nodeTransform(const LayoutNode* node, float bw, float bh) {
    const std::string& path = styleVal(node, Prop::OffsetPath);
    if (path.empty() || path == "none")
        return css::combineTransform(styleVal(node, Prop::Translate), styleVal(node, Prop::Rotate),
                                     styleVal(node, Prop::Scale), styleVal(node, Prop::Transform));
    std::string out = css::combineTransform(styleVal(node, Prop::Translate), styleVal(node, Prop::Rotate),
                                            styleVal(node, Prop::Scale), {});
    for (const std::string& part : {node->offsetTransform(bw, bh), styleVal(node, Prop::Transform)}) {
        if (part.empty() || part == "none") continue;
        if (!out.empty()) out += ' ';
        out += part;
    }
    return out;
}

// `m` about the point (x, y, z).
css::Matrix3D about(const css::Matrix3D& m, float x, float y, float z) {
    css::Matrix3D to, from;
    to.m[12] = x; to.m[13] = y; to.m[14] = z;
    from.m[12] = -x; from.m[13] = -y; from.m[14] = -z;
    return to * m * from;
}

bool addSeen(const css::Matrix3D& m, const Rect& r, FlowExtents& to) {
    if (r.width < 0.0f || (r.width == 0.0f && r.height == 0.0f)) return true;
    float seen[4];
    if (!m.projectRect(r.x, r.y, r.width, r.height, seen)) return false;
    to.add(seen[0], seen[1], seen[0] + seen[2], seen[1] + seen[3]);
    return true;
}

}  // namespace

bool holds3D(const LayoutNode* node) {
    return node && !node->isTextNode() && styleVal(node, Prop::TransformStyle) == "preserve-3d" &&
           css::preserves3D(node->computedStyle());
}

bool seenThrough(const LayoutNode* node, float bx, float by, float bw, float bh, float parentX, float parentY,
                 css::Matrix3D& out) {
    const std::string transform = nodeTransform(node, bw, bh);
    css::Matrix3D m;
    if (!transform.empty() && transform != "none") m = css::parseTransform3D(transform, bw, bh);
    const bool still = m.isIdentity();
    // (What stays in the plane is as far from the eye as before, unless what
    // is in it does not.)
    const bool deep = holds3D(node);
    if (still && !deep) return false;
    float ox, oy, oz;
    if (!still) {
        css::parseTransformOrigin3D(styleVal(node, Prop::TransformOrigin), bw, bh, ox, oy, oz);
        m = about(m, bx + ox, by + oy, oz);
    }
    const LayoutNode* parent = m.is2D() && !deep ? nullptr : node->parent();
    const float distance = parent ? css::parsePerspective(styleVal(parent, Prop::Perspective)) : 0.0f;
    if (distance > 0.0f) {
        const LayoutBox& pb = parent->box;
        css::parseTransformOrigin(styleVal(parent, Prop::PerspectiveOrigin), pb.fullWidth(), pb.fullHeight(), ox, oy);
        m = about(css::makePerspectiveMatrix(distance), parentX - pb.padding.left - pb.border.left + ox,
                  parentY - pb.padding.top - pb.border.top + oy, 0.0f) * m;
    } else if (still) {
        return false;
    }
    out = m;
    return true;
}

bool reach3D(const LayoutNode* node, const css::Matrix3D& through, FlowExtents& grow, FlowExtents& scroll) {
    bool whole = true;
    for (const LayoutNode* child : node->children()) {
        if (!child || styleVal(child, Prop::Display) == "none") continue;
        const LayoutBox& box = child->box;
        const float x = box.contentRect.x, y = box.contentRect.y;
        const Rect border{x - box.padding.left - box.border.left, y - box.padding.top - box.border.top,
                          box.fullWidth(), box.fullHeight()};
        css::Matrix3D m;
        m = seenThrough(child, border.x, border.y, border.width, border.height, 0.0f, 0.0f, m) ? through * m : through;
        if (!holds3D(child)) {
            whole &= addSeen(m, box.hitBounds, grow);
            addSeen(m, box.scrollBounds, scroll);
            continue;
        }
        whole &= addSeen(m, border, grow);
        addSeen(m, border, scroll);
        css::Matrix3D content;
        content.m[12] = x;
        content.m[13] = y;
        whole &= reach3D(child, m * content, grow, scroll);
    }
    return whole;
}

void sortNearestFirst(std::vector<HitPlane>& planes) {
    for (size_t i = 0; i < planes.size(); ++i) planes[i].order = i;
    std::erase_if(planes, [](const HitPlane& p) { return !std::isfinite(p.z); });
    std::sort(planes.begin(), planes.end(), [](const HitPlane& a, const HitPlane& b) {
        return a.z != b.z ? a.z > b.z : a.order > b.order;
    });
    for (size_t i = 0; i < planes.size();) {
        size_t j = i + 1;
        while (j < planes.size() && planes[i].z - planes[j].z < kSamePlane) ++j;
        std::sort(planes.begin() + static_cast<std::ptrdiff_t>(i), planes.begin() + static_cast<std::ptrdiff_t>(j),
                  [](const HitPlane& a, const HitPlane& b) { return a.order > b.order; });
        i = j;
    }
}

}  // namespace htmlayout::layout
