// Rows, padding and enclosures, and the two passes over a <math>.

#include "layout/math/math_build.h"

#include "css/length.h"
#include "layout/formatting_context.h"
#include "layout/math/math_layout.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <unordered_map>
#include <utility>

namespace htmlayout::layout::math {

// ---- Reading elements ----

Tag tagOf(const LayoutNode* node) {
    static const std::unordered_map<std::string_view, Tag> kTags = {
        {"math", Tag::Math}, {"mrow", Tag::Mrow}, {"mi", Tag::Mi}, {"mn", Tag::Mn}, {"mo", Tag::Mo},
        {"mtext", Tag::Mtext}, {"ms", Tag::Ms}, {"mspace", Tag::Mspace}, {"mfrac", Tag::Mfrac},
        {"msqrt", Tag::Msqrt}, {"mroot", Tag::Mroot}, {"msub", Tag::Msub}, {"msup", Tag::Msup},
        {"msubsup", Tag::Msubsup}, {"munder", Tag::Munder}, {"mover", Tag::Mover},
        {"munderover", Tag::Munderover}, {"mmultiscripts", Tag::Mmultiscripts},
        {"mprescripts", Tag::Mprescripts}, {"none", Tag::None}, {"mtable", Tag::Mtable}, {"mtr", Tag::Mtr},
        {"mlabeledtr", Tag::Mtr}, {"mtd", Tag::Mtd}, {"mstyle", Tag::Mstyle}, {"mpadded", Tag::Mpadded},
        {"mphantom", Tag::Mphantom}, {"merror", Tag::Merror}, {"semantics", Tag::Semantics},
        {"maction", Tag::Maction}, {"menclose", Tag::Menclose}, {"annotation", Tag::Annotation},
        {"annotation-xml", Tag::Annotation}, {"a", Tag::Mrow},
    };
    if (!node || node->isTextNode()) return Tag::Other;
    const std::string_view name = node->tagName();
    char lower[16];
    if (name.empty() || name.size() > sizeof lower) return Tag::Other;
    for (size_t i = 0; i < name.size(); ++i)
        lower[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(name[i])));
    const auto it = kTags.find(std::string_view(lower, name.size()));
    return it == kTags.end() ? Tag::Other : it->second;
}

bool laidOutAsMath(const LayoutNode* node) {
    if (!node || node->isTextNode()) return false;
    const Tag tag = tagOf(node);
    // As the style has it: layout reads `math` as inline-block.
    const auto& style = node->computedStyle();
    const auto it = style.find("display");
    if (it == style.end()) return false;
    const std::string& d = it->second;
    // An element MathML does not know is a row inside mathematics, and an
    // ordinary box outside it.
    if (d == "math" || d.ends_with(" math") || d.starts_with("math "))
        return tag != Tag::Other || laidOutAsMath(node->parent());
    return (tag == Tag::Mtable && d == "inline-table") || (tag == Tag::Mtr && d == "table-row") ||
           (tag == Tag::Mtd && d == "table-cell");
}

std::vector<LayoutNode*> inFlow(const LayoutNode* node) {
    std::vector<LayoutNode*> out;
    for (LayoutNode* child : node->children()) {
        if (child->isTextNode() || styleVal(child, Prop::Display) == "none") continue;
        const std::string& position = styleVal(child, Prop::Position);
        if (position != "absolute" && position != "fixed") out.push_back(child);
    }
    return out;
}

bool displayStyle(const LayoutNode* node) { return styleVal(node, Prop::MathStyle) != "compact"; }
bool rightToLeft(const LayoutNode* node) { return styleVal(node, Prop::Direction) == "rtl"; }
float fontSizeOf(const LayoutNode* node) { return resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f); }

bool equalsNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

bool flag(std::string_view value, bool otherwise) {
    if (equalsNoCase(value, "true")) return true;
    if (equalsNoCase(value, "false")) return false;
    return otherwise;
}

std::vector<std::string_view> words(std::string_view value) {
    std::vector<std::string_view> out;
    constexpr std::string_view kSpace = " \t\n\r\f";
    for (size_t at = 0; (at = value.find_first_not_of(kSpace, at)) != std::string_view::npos;) {
        const size_t end = std::min(value.find_first_of(kSpace, at), value.size());
        out.push_back(value.substr(at, end - at));
        at = end;
    }
    return out;
}

std::string_view nth(const std::vector<std::string_view>& list, size_t n) {
    return list.empty() ? std::string_view{} : list[std::min(n, list.size() - 1)];
}

float mathLength(std::string_view value, float reference, float fontSize, float otherwise) {
    const std::vector<std::string_view> parts = words(value);
    if (parts.size() != 1) return otherwise;
    const std::string text(parts[0]);
    char* end = nullptr;
    const float number = std::strtof(text.c_str(), &end);
    if (end == text.c_str() || !std::isfinite(number)) return otherwise;
    if (*end == '\0') return number == 0 ? 0 : otherwise;
    return css::resolveSingleLength(text, reference, fontSize);
}

float Face::constant(Constant c) const {
    if (font) return font->constant(c);
    return fallbackConstant(c, size, xHeight, 0.05f * size);
}

Face Builder::face(const LayoutNode* node) {
    Face f;
    f.family = styleVal(node, Prop::FontFamily);
    f.weight = styleVal(node, Prop::FontWeight);
    f.size = std::max(fontSizeOf(node), 0.01f);
    f.xHeight = metrics_.xHeight(f.family, f.size, f.weight);
    f.font = metrics_.mathFont(f.family, f.size, f.weight);
    constexpr std::string_view kScript = "ssty=";
    const std::string_view features = fontFeaturesOf(node);
    if (const size_t at = features.find(kScript); at != std::string_view::npos)
        for (size_t i = at + kScript.size(); i < features.size() && features[i] >= '0' && features[i] <= '9'; ++i)
            f.script = f.script * 10 + static_cast<uint32_t>(features[i] - '0');
    return f;
}

// ---- Boxes ----

void shiftInside(MathBox& b, float dx, float dy) {
    for (auto& child : b.children) {
        child->x += dx;
        child->y += dy;
    }
    for (MathBox::Run& run : b.runs) run.x += dx;
    for (MathPaint::Glyph& g : b.paint.glyphs) {
        g.x += dx;
        g.y += dy;
    }
    for (Rect& r : b.paint.rules) {
        r.x += dx;
        r.y += dy;
    }
    for (MathPaint::Line& l : b.paint.lines) {
        l.x1 += dx;
        l.x2 += dx;
        l.y1 += dy;
        l.y2 += dy;
    }
    for (MathPaint::Ellipse& e : b.paint.ellipses) {
        e.cx += dx;
        e.cy += dy;
    }
}

void absorb(MathBox& b, MathBox&& inner, float dx, float dy) {
    shiftInside(inner, dx, dy);
    for (auto& child : inner.children) b.children.push_back(std::move(child));
    for (MathBox::Run& run : inner.runs) b.runs.push_back(std::move(run));
    if (inner.paint.font) b.paint.font = std::move(inner.paint.font);
    b.paint.glyphs.insert(b.paint.glyphs.end(), inner.paint.glyphs.begin(), inner.paint.glyphs.end());
    b.paint.rules.insert(b.paint.rules.end(), inner.paint.rules.begin(), inner.paint.rules.end());
    b.paint.lines.insert(b.paint.lines.end(), inner.paint.lines.begin(), inner.paint.lines.end());
    b.paint.ellipses.insert(b.paint.ellipses.end(), inner.paint.ellipses.begin(), inner.paint.ellipses.end());
}

void extentOfChildren(MathBox& b) {
    if (b.children.empty()) {
        b.contentAscent = b.contentDescent = 0;
        return;
    }
    b.contentAscent = b.contentDescent = -std::numeric_limits<float>::infinity();
    for (const auto& child : b.children) {
        b.contentAscent = std::max(b.contentAscent, child->ascent - child->y);
        b.contentDescent = std::max(b.contentDescent, child->descent + child->y);
    }
}

namespace {

// Whether content stands in the middle of a box wider than it is.
bool centres(Tag tag) {
    return tag == Tag::Math || tag == Tag::Mfrac || tag == Tag::Munder || tag == Tag::Mover ||
           tag == Tag::Munderover || tag == Tag::Mtd;
}

}  // namespace

// The width and height its style gives a box in place of its content's. The
// baseline stays where it was below the top.
void Builder::size(MathBox& b, Tag tag) {
    const float fs = fontSizeOf(b.node);
    const bool borderBox = styleVal(b.node, Prop::BoxSizing) == "border-box";
    const Edges p = resolveEdges(b.node, kPaddingProps, 0, fs), r = resolveBorders(b.node, 0, fs);
    const auto used = [&](Prop given, Prop least, Prop most, float own, float edges) {
        const auto length = [&](Prop which, float otherwise) {
            const std::string& v = styleVal(b.node, which);
            if (v.empty() || v == "auto" || v == "none" || v.find('%') != std::string::npos || isIntrinsicSizingKeyword(v))
                return otherwise;
            return std::max(0.0f, resolveLength(v, 0, fs) - (borderBox ? edges : 0.0f));
        };
        float v = std::min(length(given, own), length(most, std::numeric_limits<float>::infinity()));
        if (const float floor = length(least, 0.0f); floor > 0) v = std::max(v, floor);
        return tag == Tag::Mtable ? std::max(v, own) : v;
    };
    const float width = used(Prop::Width, Prop::MinWidth, Prop::MaxWidth, b.contentWidth,
                             p.left + p.right + r.left + r.right);
    if (width != b.contentWidth) {
        const float spare = width - b.contentWidth;
        const float dx = centres(tag) ? spare / 2 : !b.mirrors && rightToLeft(b.node) ? spare : 0;
        shiftInside(b, dx, 0);
        b.accent += dx;
        b.contentWidth = width;
    }
    const float own = b.contentAscent + b.contentDescent;
    b.contentDescent += used(Prop::Height, Prop::MinHeight, Prop::MaxHeight, own, p.top + p.bottom + r.top + r.bottom) - own;
}

// The element's own edges about its content, and the right-to-left image of
// what is inside it.
void Builder::close(MathBox& b) {
    const float w = b.contentWidth;
    if (b.mirrors && rightToLeft(b.node)) {
        for (auto& child : b.children) child->x = w - child->x - child->width;
        for (MathPaint::Glyph& g : b.paint.glyphs) {
            g.x = w - g.x;
            g.sx = -g.sx;
        }
        for (Rect& r : b.paint.rules) r.x = w - r.x - r.width;
        for (MathPaint::Line& l : b.paint.lines) {
            l.x1 = w - l.x1;
            l.x2 = w - l.x2;
        }
        for (MathPaint::Ellipse& e : b.paint.ellipses) e.cx = w - e.cx;
    }
    const float fs = fontSizeOf(b.node);
    b.margin = resolveEdges(b.node, kMarginProps, 0, fs);
    b.padding = resolveEdges(b.node, kPaddingProps, 0, fs);
    b.border = resolveBorders(b.node, 0, fs);
    const float left = b.margin.left + b.border.left + b.padding.left;
    b.width = left + w + b.padding.right + b.border.right + b.margin.right;
    b.ascent = b.contentAscent + b.margin.top + b.border.top + b.padding.top;
    b.descent = b.contentDescent + b.margin.bottom + b.border.bottom + b.padding.bottom;
    if (b.accent == b.accent) b.accent += left;
}

MathBoxPtr Builder::element(LayoutNode* node, const Stretch& stretch) {
    auto box = std::make_unique<MathBox>();
    MathBox& b = *box;
    b.node = node;
    const Tag tag = tagOf(node);
    if (!laidOutAsMath(node)) {
        foreign(b);
        return box;
    }
    const Face f = face(node);
    css::setLengthFontMetrics(0, f.xHeight);
    b.mirrors = true;
    Nodes kids = inFlow(node);
    // An element with the wrong number of children is a row of them.
    const auto rowUnless = [&](size_t count) {
        if (kids.size() == count) return false;
        row(b, kids, stretch);
        return true;
    };
    switch (tag) {
    case Tag::Mi: case Tag::Mn: case Tag::Mtext: case Tag::Ms: case Tag::Annotation:
        b.mirrors = false;
        token(b, f);
        break;
    case Tag::Mo:
        b.mirrors = false;
        operatorToken(b, f, stretch);
        break;
    case Tag::Mspace: space(b, f); break;
    case Tag::Mfrac:
        if (!rowUnless(2)) fraction(b, f, kids);
        break;
    case Tag::Msqrt: radical(b, f, kids, false); break;
    case Tag::Mroot:
        if (!rowUnless(2)) radical(b, f, kids, true);
        break;
    case Tag::Msub: case Tag::Msup:
        if (!rowUnless(2)) scripts(b, f, kids, tag, stretch);
        break;
    case Tag::Msubsup:
        if (!rowUnless(3)) scripts(b, f, kids, tag, stretch);
        break;
    case Tag::Mmultiscripts:
        if (kids.empty() || tagOf(kids[0]) == Tag::Mprescripts) row(b, kids, stretch);
        else scripts(b, f, kids, tag, stretch);
        break;
    case Tag::Munder: case Tag::Mover:
        if (!rowUnless(2)) limits(b, f, kids, tag, stretch);
        break;
    case Tag::Munderover:
        if (!rowUnless(3)) limits(b, f, kids, tag, stretch);
        break;
    case Tag::Mtable: table(b, f); break;
    case Tag::Semantics: case Tag::Maction:
        // The first child is the one shown.
        if (kids.size() > 1) kids.resize(1);
        row(b, kids, stretch);
        break;
    case Tag::Mpadded: padded(b, f, kids, stretch); break;
    case Tag::Menclose: enclosed(b, f, kids); break;
    default: row(b, kids, stretch); break;
    }
    css::setLengthFontMetrics(0, f.xHeight);
    if (node != root_) size(b, tag);
    close(b);
    return box;
}

// ---- Rows ----

void Builder::row(MathBox& b, const Nodes& kids, const Stretch& stretch) {
    struct Slot {
        Operator op;
        MathBoxPtr box;
        bool fitted = false;   // grows to the height of the rest
    };
    std::vector<Slot> slots(kids.size());
    int operators = 0, others = 0;
    for (size_t i = 0; i < kids.size(); ++i) {
        slots[i].op = operatorOf(kids[i]);
        slots[i].fitted = slots[i].op.grows(Stretch::Axis::Vertical);
        if (slots[i].op.core) ++operators;
        else if (!spaceLike(kids[i])) ++others;
    }

    if (stretch.axis != Stretch::Axis::None && operators == 1 && others == 0) {
        // The operator this row embellishes grows as the row is asked to.
        for (size_t i = 0; i < kids.size(); ++i) slots[i].box = element(kids[i], slots[i].op.core ? stretch : Stretch{});
    } else {
        Stretch fit;
        fit.axis = Stretch::Axis::Vertical;
        bool any = false;
        const auto measure = [&](const MathBox& box) {
            fit.ascent = any ? std::max(fit.ascent, box.ascent) : box.ascent;
            fit.descent = any ? std::max(fit.descent, box.descent) : box.descent;
            any = true;
        };
        for (size_t i = 0; i < kids.size(); ++i) {
            if (slots[i].fitted) continue;
            slots[i].box = element(kids[i]);
            if (!spaceLike(kids[i]) || slots[i].box->ascent + slots[i].box->descent > 0) measure(*slots[i].box);
        }
        if (!any)
            for (size_t i = 0; i < kids.size(); ++i)
                if (slots[i].fitted) measure(*element(kids[i]));
        for (size_t i = 0; i < kids.size(); ++i)
            if (slots[i].fitted) slots[i].box = element(kids[i], fit);
    }

    // A row that is itself an embellished operator is spaced by the row it is in.
    const bool spaced = tagOf(b.node) == Tag::Math || !coreOperator(b.node);
    float x = 0;
    for (Slot& slot : slots) {
        if (spaced) x += slot.op.lspace;
        slot.box->x = x;
        x += slot.box->width + (spaced ? slot.op.rspace : 0.0f);
    }
    if (slots.size() == 1) {
        const MathBox& only = *slots[0].box;
        b.italic = only.italic;
        b.accent = only.x + only.accent;
        b.glyph = only.glyph;
        b.glyphFont = only.glyphFont;
    }
    b.contentWidth = std::max(0.0f, x);
    for (Slot& slot : slots) b.children.push_back(std::move(slot.box));
    extentOfChildren(b);
}

void Builder::padded(MathBox& b, const Face& f, const Nodes& kids, const Stretch& stretch) {
    row(b, kids, stretch);
    // Lengths only: a percentage is as if the attribute were absent.
    const auto read = [&](const char* name, float own) {
        const std::string_view value = b.node->attribute(name);
        return value.find('%') == std::string_view::npos ? mathLength(value, 0, f.size, own) : own;
    };
    const auto extent = [&](const char* name, float own) {
        const float given = read(name, own);
        return given == own ? own : std::max(0.0f, given);
    };
    b.contentWidth = extent("width", b.contentWidth);
    b.contentAscent = extent("height", b.contentAscent);
    b.contentDescent = extent("depth", b.contentDescent);
    const float dx = std::max(0.0f, read("lspace", 0)), dy = read("voffset", 0);
    shiftInside(b, dx, -dy);
    b.accent += dx;
}

void Builder::enclosed(MathBox& b, const Face& f, const Nodes& kids) {
    std::vector<std::string_view> notations = words(b.node->attribute("notation"));
    if (notations.empty()) notations = {"longdiv"};
    const auto has = [&](std::string_view name) {
        return std::find(notations.begin(), notations.end(), name) != notations.end();
    };
    if (has("radical")) {
        radical(b, f, kids, false);
        return;
    }
    row(b, kids, {});
    const float t = f.constant(Constant::FractionRuleThickness);
    const bool box = has("box") || has("roundedbox");
    const bool circle = has("circle");
    bool left = box || has("left") || has("longdiv"), right = box || has("right") || has("actuarial") || has("madruwb");
    bool top = box || has("top") || has("longdiv") || has("actuarial"), bottom = box || has("bottom") || has("madruwb");
    const float pad = (left || right || top || bottom || circle) ? 0.3f * f.size : 0;
    float dx = pad, dy = pad;
    if (circle) {
        // The ellipse of the content's proportions that its corners lie on.
        dx = std::max(dx, b.contentWidth * 0.2072f + t);
        dy = std::max(dy, (b.contentAscent + b.contentDescent) * 0.2072f + t);
    }
    shiftInside(b, dx, 0);
    b.accent += dx;
    const float w = b.contentWidth + 2 * dx, up = b.contentAscent + dy, down = b.contentDescent + dy;
    b.contentWidth = w;
    b.contentAscent = up;
    b.contentDescent = down;
    if (left) b.paint.rules.push_back({0, -up, t, up + down});
    if (right) b.paint.rules.push_back({w - t, -up, t, up + down});
    if (top) b.paint.rules.push_back({0, -up, w, t});
    if (bottom) b.paint.rules.push_back({0, down - t, w, t});
    if (has("horizontalstrike")) b.paint.rules.push_back({0, (down - up - t) / 2, w, t});
    if (has("verticalstrike")) b.paint.rules.push_back({(w - t) / 2, -up, t, up + down});
    if (has("updiagonalstrike")) b.paint.lines.push_back({0, down, w, -up, t});
    if (has("downdiagonalstrike")) b.paint.lines.push_back({0, -up, w, down, t});
    if (circle)
        b.paint.ellipses.push_back({w / 2, (down - up) / 2, (w - t) / 2, (up + down - t) / 2, t});
}

// ---- Placing ----

void Builder::place(MathBox& b, float parentAscent) {
    LayoutNode* n = b.node;
    const float left = b.margin.left + b.border.left + b.padding.left;
    if (!b.foreign) {
        claimForParentFlow(n);
        fill(b);
        n->box.margin = b.margin;
        n->box.padding = b.padding;
        n->box.border = b.border;
    }
    n->box.contentRect.x = b.x + left;
    n->box.contentRect.y = parentAscent + b.y - b.contentAscent;
}

void Builder::fill(MathBox& b) {
    LayoutBox& box = b.node->box;
    const float height = std::max(0.0f, b.contentAscent + b.contentDescent);
    box.contentRect.width = std::max(0.0f, b.contentWidth);
    box.contentRect.height = height;
    box.naturalWidth = box.contentRect.width;
    box.naturalHeight = height;
    box.flowHeight = height;
    box.baselineOffset = std::max(0.0f, b.contentAscent);
    box.firstBaselineOffset = box.baselineOffset;

    box.math.reset();
    if (!b.paint.empty()) {
        auto paint = std::make_shared<MathPaint>(std::move(b.paint));
        for (MathPaint::Glyph& g : paint->glyphs) g.y += b.contentAscent;
        for (Rect& r : paint->rules) r.y += b.contentAscent;
        for (MathPaint::Line& l : paint->lines) {
            l.y1 += b.contentAscent;
            l.y2 += b.contentAscent;
        }
        for (MathPaint::Ellipse& e : paint->ellipses) e.cy += b.contentAscent;
        box.math = std::move(paint);
    }

    // Text that is not shown keeps one empty run, which says so.
    for (LayoutNode* child : b.node->children())
        if (child->isTextNode()) child->box.textRuns.assign(1, PlacedTextRun{});
    if (!b.runs.empty()) {
        const std::string& family = styleVal(b.node, Prop::FontFamily);
        const std::string& weight = styleVal(b.node, Prop::FontWeight);
        const float size = std::max(fontSizeOf(b.node), 0.01f);
        const float top = b.contentAscent - metrics_.ascent(family, size, weight);
        const float line = metrics_.naturalHeight(family, size, weight);
        for (MathBox::Run& r : b.runs) {
            PlacedTextRun& run = r.node->box.textRuns.front();
            run.srcEnd = r.sourceLength;
            run.x = r.x;
            run.y = top;
            run.width = r.width;
            run.height = line;
            run.text = std::move(r.text);
            r.node->box.contentRect = {r.x, top, r.width, line};
        }
    }

    std::vector<const LayoutNode*> placed;
    for (auto& child : b.children) {
        place(*child, b.contentAscent);
        placed.push_back(child->node);
    }
    for (LayoutNode* child : b.node->children()) {
        if (child->isTextNode() || std::find(placed.begin(), placed.end(), child) != placed.end()) continue;
        const std::string& position = styleVal(child, Prop::Position);
        if (styleVal(child, Prop::Display) != "none" && (position == "absolute" || position == "fixed")) continue;
        clearHiddenBox(child);
        child->box.dirty = false;
    }
}

// ---- The root ----

bool isMathRoot(const LayoutNode* node) {
    if (!node || node->isTextNode()) return false;
    // Nearly every node is told by its display, which layout has at hand.
    const std::string& d = styleVal(node, Prop::Display);
    if (d != "inline-block" && d != "inline-table" && d != "table-cell" && d.find("math") == std::string::npos) return false;
    return laidOutAsMath(node);
}

float mathContentWidth(LayoutNode* node, TextMetrics& metrics) {
    const float width = Builder(metrics, node).element(node)->contentWidth;
    css::setLengthFontMetrics(0, 0);
    return width;
}

void layoutMath(LayoutNode* node, float availableWidth, TextMetrics& metrics) {
    Builder builder(metrics, node);
    const MathBoxPtr measured = builder.element(node);
    MathBox& b = *measured;
    const float fs = fontSizeOf(node);
    LayoutBox& box = node->box;
    box.margin = resolveEdges(node, kMarginProps, availableWidth, fs);
    box.padding = resolveEdges(node, kPaddingProps, availableWidth, fs);
    box.border = resolveBorders(node, availableWidth, fs);
    const float aside = box.padding.left + box.padding.right + box.border.left + box.border.right;
    const float above = box.padding.top + box.padding.bottom + box.border.top + box.border.bottom;
    const bool borderBox = styleVal(node, Prop::BoxSizing) == "border-box";
    const std::string& display = styleVal(node, Prop::Display);
    const bool isBlock = display != "inline-block" && display != "inline-table";

    float width = b.contentWidth;
    const std::string& w = styleVal(node, Prop::Width);
    if (node->overrideContentWidth >= 0)
        width = node->overrideContentWidth;
    else if (!w.empty() && w != "auto" && !isIntrinsicSizingKeyword(w))
        width = std::max(0.0f, resolveLength(w, availableWidth, fs) - (borderBox ? aside : 0));
    else if (isBlock && w != "min-content" && w != "max-content" && w != "fit-content")
        width = std::max(0.0f, availableWidth - aside - box.margin.left - box.margin.right);
    if (node->overrideContentWidth < 0) {
        const auto bound = [&](Prop which) {   // below 0 for none
            const std::string& v = styleVal(node, which);
            if (v.empty() || v == "auto" || v == "none" || isIntrinsicSizingKeyword(v)) return -1.0f;
            return std::max(0.0f, resolveLength(v, availableWidth, fs) - (borderBox ? aside : 0.0f));
        };
        if (const float most = bound(Prop::MaxWidth); most >= 0) width = std::min(width, most);
        width = std::max(width, bound(Prop::MinWidth));
    }

    // What does not fit starts at the leading edge.
    const float spare = width - b.contentWidth;
    if (isBlock && spare > 0 && centres(tagOf(node))) shiftInside(b, spare / 2, 0);
    else if (rightToLeft(node)) shiftInside(b, spare, 0);
    b.contentWidth = width;
    b.contentAscent = std::max(0.0f, b.contentAscent);
    b.contentDescent = std::max(0.0f, b.contentDescent);
    builder.fill(b);

    const std::string& h = styleVal(node, Prop::Height);
    if (!h.empty() && h != "auto" && h.find('%') == std::string::npos && !isIntrinsicSizingKeyword(h))
        box.contentRect.height = std::max(0.0f, resolveLength(h, 0, fs) - (borderBox ? above : 0));
    css::setLengthFontMetrics(0, 0);
}

}  // namespace htmlayout::layout::math
