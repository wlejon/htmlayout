#include "css/logical.h"
#include <utility>

namespace htmlayout::css {

namespace {

constexpr std::string_view kBoxes[] = {"margin-", "padding-", "border-", "inset-"};

// "min-inline-size" as {"min-", "inline"}; the axis is empty for no size.
std::pair<std::string_view, std::string_view> sizeAxis(std::string_view property) {
    std::string_view head, rest = property;
    for (const std::string_view of : {std::string_view("min-"), std::string_view("max-"), std::string_view("contain-intrinsic-")})
        if (rest.starts_with(of)) {
            head = rest.substr(0, of.size());
            rest.remove_prefix(of.size());
            break;
        }
    if (rest == "inline-size") return {head, "inline"};
    if (rest == "block-size") return {head, "block"};
    return {};
}

// What follows "margin-", "border-" and so on in a flow-relative name.
std::string_view boxAxis(std::string_view property, std::string_view& head) {
    for (const std::string_view box : kBoxes) {
        if (!property.starts_with(box)) continue;
        const std::string_view rest = property.substr(box.size());
        for (const std::string_view axis : {std::string_view("inline"), std::string_view("block")})
            if (rest.starts_with(axis) && (rest.size() == axis.size() || rest[axis.size()] == '-')) {
                head = box;
                return rest;
            }
    }
    return {};
}

} // namespace

FlowSides flowSides(std::string_view writingMode, std::string_view direction) {
    const bool rtl = direction == "rtl";
    FlowSides f;
    f.vertical = writingMode.starts_with("vertical-") || writingMode.starts_with("sideways-");
    if (!f.vertical) {
        if (rtl) std::swap(f.inlineStart, f.inlineEnd);
        return f;
    }
    f.blockStart = "right";
    f.blockEnd = "left";
    if (writingMode.ends_with("-lr")) std::swap(f.blockStart, f.blockEnd);
    f.inlineStart = "top";
    f.inlineEnd = "bottom";
    // sideways-lr alone runs up the page.
    if (rtl != (writingMode == "sideways-lr")) std::swap(f.inlineStart, f.inlineEnd);
    return f;
}

FlowSides flowSides(const ComputedStyle& style) {
    const auto mode = style.find("writing-mode"), direction = style.find("direction");
    return flowSides(mode == style.end() ? std::string_view{} : std::string_view(mode->second),
                     direction == style.end() ? std::string_view{} : std::string_view(direction->second));
}

bool isLogicalProperty(std::string_view property) {
    std::string_view head;
    return !sizeAxis(property).second.empty() || !boxAxis(property, head).empty();
}

std::string physicalProperty(std::string_view property, const FlowSides& flow) {
    if (const auto [minMax, axis] = sizeAxis(property); !axis.empty())
        return std::string(minMax) + ((axis == "inline") != flow.vertical ? "width" : "height");

    std::string_view head;
    const std::string_view rest = boxAxis(property, head);
    const std::pair<std::string_view, std::string_view> sides[] = {
        {"inline-start", flow.inlineStart},
        {"inline-end", flow.inlineEnd},
        {"block-start", flow.blockStart},
        {"block-end", flow.blockEnd},
    };
    for (const auto& [logical, side] : sides) {
        if (!rest.starts_with(logical)) continue;
        const std::string_view tail = rest.substr(logical.size());   // "-width" of a border
        if ((head == "border-") == tail.empty()) return {};          // border-inline-start is a shorthand
        std::string out = head == "inset-" ? std::string() : std::string(head);
        out += side;
        out += tail;
        return out;
    }
    return {};
}

std::vector<ExpandedDecl> expandDeclaration(const std::string& property, const std::string& value, const FlowSides& flow) {
    if (const std::string_view now = aliasedProperty(property); !now.empty())
        return expandDeclaration(std::string(now), value, flow);
    if (!isLogicalProperty(property)) return expandShorthand(property, value);
    if (std::string physical = physicalProperty(property, flow); !physical.empty()) return {{std::move(physical), value}};

    // The shorthands come out with their inline sides by name, and their block
    // sides as the top and bottom.
    std::vector<ExpandedDecl> out = expandShorthand(property, value);
    for (ExpandedDecl& d : out) {
        if (std::string physical = physicalProperty(d.property, flow); !physical.empty()) {
            d.property = std::move(physical);
            continue;
        }
        for (const auto& [side, to] : {std::pair<std::string_view, std::string_view>{"top", flow.blockStart},
                                       std::pair<std::string_view, std::string_view>{"bottom", flow.blockEnd}}) {
            const size_t at = d.property.find(side);
            if (at == std::string::npos) continue;
            d.property.replace(at, side.size(), to);
            break;
        }
    }
    return out;
}

} // namespace htmlayout::css
