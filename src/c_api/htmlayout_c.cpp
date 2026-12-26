#include "htmlayout/htmlayout_c.h"

#include "css/cascade.h"
#include "css/color.h"
#include "css/parser.h"
#include "css/selector.h"
#include "css/ua_stylesheet.h"
#include "layout/box.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using htmlayout::css::Cascade;
using htmlayout::css::Color;
using htmlayout::css::ComputedStyle;
using htmlayout::css::ElementRef;
using htmlayout::css::MediaContext;
using htmlayout::css::Origin;
using htmlayout::css::Stylesheet;
using htmlayout::css::defaultUserAgentStylesheet;
using htmlayout::css::parse;
using htmlayout::css::tryParseColor;
using htmlayout::layout::LayoutBox;
using htmlayout::layout::LayoutNode;
using htmlayout::layout::TextMetrics;
using htmlayout::layout::Viewport;
using htmlayout::layout::applyOverflowClipping;
using htmlayout::layout::hitTest;
using htmlayout::layout::layoutTree;
using htmlayout::layout::markDirty;
using htmlayout::layout::markSubtreeDirty;

struct ElementAdapter : public ElementRef {
    virtual ElementRef* adaptElemParent() const = 0;
    virtual std::span<ElementRef* const> adaptElemChildren() const = 0;

    ElementRef* parent() const override { return adaptElemParent(); }
    std::span<ElementRef* const> children() const override { return adaptElemChildren(); }
};

struct LayoutAdapter : public LayoutNode {
    virtual LayoutNode* adaptLayoutParent() const = 0;
    virtual std::span<LayoutNode* const> adaptLayoutChildren() const = 0;

    LayoutNode* parent() const override { return adaptLayoutParent(); }
    std::span<LayoutNode* const> children() const override { return adaptLayoutChildren(); }
};

struct SheetEntry {
    bool isUa = false;
    Stylesheet parsed;
};

class BridgeTextMetrics final : public TextMetrics {
public:
    explicit BridgeTextMetrics(const hl_text_metrics* m) : m_(m) {}

    float measureWidth(std::string_view text, std::string_view fontFamily,
                       float fontSize, std::string_view fontWeight) override {
        ++measureCalls;
        if (m_ && m_->measure_width) {
            std::string ff(fontFamily);
            std::string fw(fontWeight);
            std::string tx(text);
            return m_->measure_width(m_->userdata, tx.data(), tx.size(),
                                     ff.c_str(), fontSize, fw.c_str());
        }
        return static_cast<float>(text.size()) * fontSize * 0.6f;
    }

    float lineHeight(std::string_view fontFamily, float fontSize,
                     std::string_view fontWeight) override {
        if (m_ && m_->line_height) {
            std::string ff(fontFamily);
            std::string fw(fontWeight);
            return m_->line_height(m_->userdata, ff.c_str(), fontSize, fw.c_str());
        }
        return fontSize * 1.2f;
    }

    float ascent(std::string_view fontFamily, float fontSize,
                 std::string_view fontWeight) override {
        if (m_ && m_->ascent) {
            std::string ff(fontFamily);
            std::string fw(fontWeight);
            return m_->ascent(m_->userdata, ff.c_str(), fontSize, fw.c_str());
        }
        return TextMetrics::ascent(fontFamily, fontSize, fontWeight);
    }

private:
    const hl_text_metrics* m_;
};

} // namespace

struct hl_node final : public ElementAdapter, public LayoutAdapter {
    hl_document* doc = nullptr;
    bool isText = false;
    std::string tag;
    std::string text;
    std::string elemId;
    std::string classes;
    std::string inlineStyle;
    std::map<std::string, std::string, std::less<>> attrs;

    hl_node* parentNode = nullptr;
    std::vector<hl_node*> allChildren;
    std::vector<ElementRef*> elementChildren;
    std::vector<LayoutNode*> layoutChildren;

    uint32_t stateMask = 0;
    bool hasIntrinsic = false;
    float intrinsicW = 0.0f;
    float intrinsicH = 0.0f;
    void* userdata = nullptr;
    ComputedStyle style;

    ElementRef* adaptElemParent() const override { return parentNode; }
    std::span<ElementRef* const> adaptElemChildren() const override { return elementChildren; }

    LayoutNode* adaptLayoutParent() const override { return parentNode; }
    std::span<LayoutNode* const> adaptLayoutChildren() const override { return layoutChildren; }

    std::string_view tagName() const override { return tag; }
    std::string_view id() const override { return elemId; }
    std::string_view className() const override { return classes; }

    std::string_view getAttribute(std::string_view name) const override {
        auto it = attrs.find(name);
        return it != attrs.end() ? std::string_view(it->second) : std::string_view{};
    }
    bool hasAttribute(std::string_view name) const override {
        return attrs.find(name) != attrs.end();
    }
    bool hasTextChildren() const override {
        for (const hl_node* c : allChildren) {
            if (c && c->isText) return true;
        }
        return false;
    }
    int childIndex() const override {
        if (!parentNode) return 0;
        int idx = 0;
        for (const hl_node* c : parentNode->allChildren) {
            if (!c || c->isText) continue;
            if (c == this) return idx;
            ++idx;
        }
        return 0;
    }
    int childIndexOfType() const override {
        if (!parentNode) return 0;
        int idx = 0;
        for (const hl_node* c : parentNode->allChildren) {
            if (!c || c->isText) continue;
            if (c == this) return idx;
            if (c->tag == tag) ++idx;
        }
        return 0;
    }
    int siblingCount() const override {
        if (!parentNode) return 1;
        return static_cast<int>(parentNode->elementChildren.size());
    }
    int siblingCountOfType() const override {
        if (!parentNode) return 1;
        int count = 0;
        for (const hl_node* c : parentNode->allChildren) {
            if (c && !c->isText && c->tag == tag) ++count;
        }
        return count;
    }
    bool forEachAttribute(AttributeVisitor fn, void* ctx) const override {
        if (!fn) return true;
        for (const auto& [k, v] : attrs) {
            fn(ctx, k, v);
        }
        return true;
    }

    bool isHovered() const override { return (stateMask & HL_STATE_HOVER) != 0; }
    bool isFocused() const override { return (stateMask & HL_STATE_FOCUS) != 0; }
    bool isActive() const override { return (stateMask & HL_STATE_ACTIVE) != 0; }
    bool isChecked() const override { return (stateMask & HL_STATE_CHECKED) != 0; }
    bool isDisabled() const override { return (stateMask & HL_STATE_DISABLED) != 0; }
    bool isEnabled() const override { return (stateMask & HL_STATE_DISABLED) == 0; }
    bool isLink() const override { return (stateMask & HL_STATE_LINK) != 0; }
    bool isVisited() const override { return (stateMask & HL_STATE_VISITED) != 0; }
    bool isFocusWithin() const override { return (stateMask & HL_STATE_FOCUS_WITHIN) != 0; }
    bool isFocusVisible() const override { return (stateMask & HL_STATE_FOCUS_VISIBLE) != 0; }

    bool isTextNode() const override { return isText; }
    std::string_view textContent() const override { return text; }
    const ComputedStyle& computedStyle() const override { return style; }
    std::string_view attribute(std::string_view name) const override {
        return getAttribute(name);
    }
    bool intrinsicSize(float& w, float& h, float /*maxWidth*/) const override {
        if (!hasIntrinsic) return false;
        w = intrinsicW;
        h = intrinsicH;
        return true;
    }

    void rebuildChildCaches() {
        elementChildren.clear();
        layoutChildren.clear();
        elementChildren.reserve(allChildren.size());
        layoutChildren.reserve(allChildren.size());
        for (hl_node* c : allChildren) {
            if (!c) continue;
            layoutChildren.push_back(static_cast<LayoutNode*>(c));
            if (!c->isText) {
                elementChildren.push_back(static_cast<ElementRef*>(c));
            }
        }
    }
};

struct hl_document {
    std::vector<std::unique_ptr<hl_node>> nodes;
    hl_node* root = nullptr;
    std::vector<SheetEntry> sheets;
    Cascade cascade;
    bool cascadeDirty = true;
    bool stylesDirty = true;
    float lastMediaW = 0.0f;
    float lastMediaH = 0.0f;

    void rebuildCascade(float vw, float vh) {
        cascade.clear();
        MediaContext media;
        media.viewportWidth = vw;
        media.viewportHeight = vh;
        for (const auto& entry : sheets) {
            if (entry.isUa) {
                cascade.addStylesheet(defaultUserAgentStylesheet(), nullptr, &media, Origin::UserAgent);
            } else {
                cascade.addStylesheet(entry.parsed, nullptr, &media, Origin::Author);
            }
        }
        lastMediaW = vw;
        lastMediaH = vh;
        cascadeDirty = false;
    }

    void resolveSubtree(hl_node* node, const ComputedStyle* parentStyle, bool markChanged) {
        if (!node) return;
        if (!node->isText) {
            ComputedStyle next = cascade.resolve(*static_cast<const ElementRef*>(node),
                                                 node->inlineStyle, parentStyle);
            if (markChanged && next != node->style) {
                markDirty(static_cast<LayoutNode*>(node));
            }
            node->style = std::move(next);
            for (hl_node* child : node->allChildren) {
                resolveSubtree(child, &node->style, markChanged);
            }
        } else if (parentStyle) {
            if (markChanged && *parentStyle != node->style) {
                markDirty(static_cast<LayoutNode*>(node));
            }
            node->style = *parentStyle;
        }
    }

    void resolveAll(float vw, float vh, bool markChanged) {
        if (cascadeDirty || vw != lastMediaW || vh != lastMediaH) {
            rebuildCascade(vw, vh);
            stylesDirty = true;
        }
        if (root && stylesDirty) {
            resolveSubtree(root, nullptr, markChanged);
            stylesDirty = false;
        }
    }
};

extern "C" {

HTMLAYOUT_API const char* hl_version_string(void) {
    return "0.1.0";
}

HTMLAYOUT_API int hl_version_major(void) { return HTMLAYOUT_VERSION_MAJOR; }
HTMLAYOUT_API int hl_version_minor(void) { return HTMLAYOUT_VERSION_MINOR; }
HTMLAYOUT_API int hl_version_patch(void) { return HTMLAYOUT_VERSION_PATCH; }

HTMLAYOUT_API hl_document* hl_document_create(void) {
    try {
        return new hl_document();
    } catch (...) {
        return nullptr;
    }
}

HTMLAYOUT_API void hl_document_destroy(hl_document* doc) {
    delete doc;
}

HTMLAYOUT_API hl_node* hl_node_create_element(hl_document* doc, const char* tag) {
    if (!doc) return nullptr;
    try {
        auto node = std::make_unique<hl_node>();
        node->doc = doc;
        node->isText = false;
        node->tag = tag ? tag : "div";
        hl_node* ptr = node.get();
        doc->nodes.push_back(std::move(node));
        doc->stylesDirty = true;
        return ptr;
    } catch (...) {
        return nullptr;
    }
}

HTMLAYOUT_API hl_node* hl_node_create_text(hl_document* doc, const char* text) {
    if (!doc) return nullptr;
    try {
        auto node = std::make_unique<hl_node>();
        node->doc = doc;
        node->isText = true;
        node->text = text ? text : "";
        hl_node* ptr = node.get();
        doc->nodes.push_back(std::move(node));
        return ptr;
    } catch (...) {
        return nullptr;
    }
}

HTMLAYOUT_API bool hl_node_append_child(hl_node* parent, hl_node* child) {
    if (!parent || !child || parent == child || parent->doc != child->doc || parent->isText) {
        return false;
    }
    // Reject cycles: child cannot be an ancestor of parent.
    for (hl_node* anc = parent->parentNode; anc; anc = anc->parentNode) {
        if (anc == child) return false;
    }
    try {
        if (child->parentNode) {
            hl_node_remove_child(child->parentNode, child);
        }
        child->parentNode = parent;
        parent->allChildren.push_back(child);
        parent->rebuildChildCaches();
        markDirty(static_cast<LayoutNode*>(parent));
        if (parent->doc) parent->doc->stylesDirty = true;
        return true;
    } catch (...) {
        return false;
    }
}

HTMLAYOUT_API bool hl_node_remove_child(hl_node* parent, hl_node* child) {
    if (!parent || !child || child->parentNode != parent) return false;
    try {
        auto it = std::find(parent->allChildren.begin(), parent->allChildren.end(), child);
        if (it == parent->allChildren.end()) return false;
        parent->allChildren.erase(it);
        child->parentNode = nullptr;
        parent->rebuildChildCaches();
        markDirty(static_cast<LayoutNode*>(parent));
        if (parent->doc) parent->doc->stylesDirty = true;
        return true;
    } catch (...) {
        return false;
    }
}

HTMLAYOUT_API void hl_document_set_root(hl_document* doc, hl_node* root) {
    if (!doc) return;
    if (root && root->doc != doc) return;
    doc->root = root;
    doc->stylesDirty = true;
    if (root) {
        markSubtreeDirty(static_cast<LayoutNode*>(root));
    }
}

HTMLAYOUT_API hl_node* hl_document_get_root(const hl_document* doc) {
    return doc ? doc->root : nullptr;
}

HTMLAYOUT_API const char* hl_node_tag(const hl_node* node) {
    if (!node || node->isText) return nullptr;
    return node->tag.c_str();
}

HTMLAYOUT_API bool hl_node_is_text(const hl_node* node) {
    return node ? node->isText : false;
}

HTMLAYOUT_API hl_node* hl_node_parent(const hl_node* node) {
    return node ? node->parentNode : nullptr;
}

HTMLAYOUT_API size_t hl_node_child_count(const hl_node* node) {
    return node ? node->allChildren.size() : 0;
}

HTMLAYOUT_API hl_node* hl_node_child_at(const hl_node* node, size_t index) {
    if (!node || index >= node->allChildren.size()) return nullptr;
    return node->allChildren[index];
}

HTMLAYOUT_API void hl_node_set_id(hl_node* node, const char* id) {
    if (!node || node->isText) return;
    try {
        node->elemId = id ? id : "";
        if (node->elemId.empty()) {
            node->attrs.erase("id");
        } else {
            node->attrs["id"] = node->elemId;
        }
        if (node->doc) node->doc->stylesDirty = true;
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_node_set_class(hl_node* node, const char* cls) {
    if (!node || node->isText) return;
    try {
        node->classes = cls ? cls : "";
        if (node->classes.empty()) {
            node->attrs.erase("class");
        } else {
            node->attrs["class"] = node->classes;
        }
        if (node->doc) node->doc->stylesDirty = true;
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_node_set_attr(hl_node* node, const char* name, const char* value) {
    if (!node || node->isText || !name) return;
    try {
        std::string key(name);
        std::string val(value ? value : "");
        if (key == "id") {
            node->elemId = val;
        } else if (key == "class") {
            node->classes = val;
        } else if (key == "style") {
            node->inlineStyle = val;
        }
        node->attrs[std::move(key)] = std::move(val);
        markDirty(static_cast<LayoutNode*>(node));
        if (node->doc) node->doc->stylesDirty = true;
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_node_remove_attr(hl_node* node, const char* name) {
    if (!node || node->isText || !name) return;
    try {
        std::string key(name);
        if (key == "id") {
            node->elemId.clear();
        } else if (key == "class") {
            node->classes.clear();
        } else if (key == "style") {
            node->inlineStyle.clear();
        }
        node->attrs.erase(key);
        markDirty(static_cast<LayoutNode*>(node));
        if (node->doc) node->doc->stylesDirty = true;
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_node_set_inline_style(hl_node* node, const char* css_text) {
    if (!node || node->isText) return;
    try {
        node->inlineStyle = css_text ? css_text : "";
        markDirty(static_cast<LayoutNode*>(node));
        if (node->doc) node->doc->stylesDirty = true;
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_node_set_text(hl_node* node, const char* text) {
    if (!node || !node->isText) return;
    try {
        node->text = text ? text : "";
        markDirty(static_cast<LayoutNode*>(node));
        if (node->parentNode) {
            markDirty(static_cast<LayoutNode*>(node->parentNode));
        }
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_node_set_state(hl_node* node, uint32_t state_mask) {
    if (!node || node->isText) return;
    if (node->stateMask != state_mask) {
        node->stateMask = state_mask;
        if (node->doc) node->doc->stylesDirty = true;
    }
}

HTMLAYOUT_API void hl_node_set_intrinsic_size(hl_node* node, float width, float height) {
    if (!node || node->isText) return;
    node->hasIntrinsic = true;
    node->intrinsicW = width;
    node->intrinsicH = height;
    markDirty(static_cast<LayoutNode*>(node));
}

HTMLAYOUT_API void hl_node_clear_intrinsic_size(hl_node* node) {
    if (!node || node->isText) return;
    node->hasIntrinsic = false;
    node->intrinsicW = 0.0f;
    node->intrinsicH = 0.0f;
    markDirty(static_cast<LayoutNode*>(node));
}

HTMLAYOUT_API void hl_node_set_userdata(hl_node* node, void* userdata) {
    if (node) node->userdata = userdata;
}

HTMLAYOUT_API void* hl_node_get_userdata(const hl_node* node) {
    return node ? node->userdata : nullptr;
}

HTMLAYOUT_API void hl_document_add_ua_stylesheet(hl_document* doc) {
    if (!doc) return;
    try {
        SheetEntry entry;
        entry.isUa = true;
        doc->sheets.push_back(std::move(entry));
        doc->cascadeDirty = true;
        doc->stylesDirty = true;
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_document_add_stylesheet(hl_document* doc, const char* css_text) {
    if (!doc || !css_text) return;
    try {
        SheetEntry entry;
        entry.isUa = false;
        entry.parsed = parse(std::string(css_text));
        doc->sheets.push_back(std::move(entry));
        doc->cascadeDirty = true;
        doc->stylesDirty = true;
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_document_clear_stylesheets(hl_document* doc) {
    if (!doc) return;
    doc->sheets.clear();
    doc->cascade.clear();
    doc->cascadeDirty = true;
    doc->stylesDirty = true;
}

HTMLAYOUT_API void hl_document_resolve_styles(hl_document* doc) {
    if (!doc) return;
    try {
        doc->resolveAll(doc->lastMediaW, doc->lastMediaH, true);
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_document_layout(hl_document* doc, float viewport_w, float viewport_h,
                                      const hl_text_metrics* metrics) {
    if (!doc || !doc->root) return;
    try {
        doc->resolveAll(viewport_w, viewport_h, false);
        markSubtreeDirty(static_cast<LayoutNode*>(doc->root));
        BridgeTextMetrics tm(metrics);
        layoutTree(static_cast<LayoutNode*>(doc->root), Viewport{viewport_w, viewport_h}, tm);
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_document_layout_incremental(hl_document* doc, float viewport_w, float viewport_h,
                                                  const hl_text_metrics* metrics) {
    if (!doc || !doc->root) return;
    try {
        doc->resolveAll(viewport_w, viewport_h, true);
        BridgeTextMetrics tm(metrics);
        layoutTree(static_cast<LayoutNode*>(doc->root), Viewport{viewport_w, viewport_h}, tm);
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_document_apply_overflow_clipping(hl_document* doc) {
    if (!doc || !doc->root) return;
    try {
        applyOverflowClipping(static_cast<LayoutNode*>(doc->root));
    } catch (...) {
    }
}

HTMLAYOUT_API void hl_node_mark_dirty(hl_node* node) {
    if (!node) return;
    markDirty(static_cast<LayoutNode*>(node));
}

HTMLAYOUT_API void hl_node_mark_subtree_dirty(hl_node* node) {
    if (!node) return;
    markSubtreeDirty(static_cast<LayoutNode*>(node));
}

HTMLAYOUT_API bool hl_node_get_box(const hl_node* node, hl_box* out) {
    if (!node || !out) return false;
    const LayoutBox& b = node->box;
    out->content_rect = {b.contentRect.x, b.contentRect.y,
                         b.contentRect.width, b.contentRect.height};
    out->margin = {b.margin.top, b.margin.right, b.margin.bottom, b.margin.left};
    out->padding = {b.padding.top, b.padding.right, b.padding.bottom, b.padding.left};
    out->border = {b.border.top, b.border.right, b.border.bottom, b.border.left};
    out->natural_width = b.naturalWidth;
    out->natural_height = b.naturalHeight;
    out->baseline_offset = htmlayout::layout::hasBaseline(b.baselineOffset) ? b.baselineOffset : -1.0f;
    out->text_truncated = b.textTruncated;
    out->clamp_hidden = b.clampHidden;
    return true;
}

HTMLAYOUT_API size_t hl_node_text_run_count(const hl_node* node) {
    return node ? node->box.textRuns.size() : 0;
}

HTMLAYOUT_API bool hl_node_get_text_run(const hl_node* node, size_t index, hl_text_run* out) {
    if (!node || !out || index >= node->box.textRuns.size()) return false;
    const auto& run = node->box.textRuns[index];
    out->src_start = run.srcStart;
    out->src_end = run.srcEnd;
    out->x = run.x;
    out->y = run.y;
    out->width = run.width;
    out->height = run.height;
    out->text = run.text.c_str();
    out->text_len = run.text.size();
    return true;
}

HTMLAYOUT_API const char* hl_node_get_style(const hl_node* node, const char* prop_name) {
    if (!node || !prop_name) return nullptr;
    try {
        std::string_view prop(prop_name);
        if (ComputedStyle::isCustom(prop)) {
            const std::string* val = node->style.customProperty(prop);
            return val ? val->c_str() : nullptr;
        }
        auto it = node->style.find(prop);
        return it != node->style.end() ? it->second.c_str() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

HTMLAYOUT_API hl_node* hl_document_hit_test(hl_document* doc, float x, float y) {
    if (!doc || !doc->root) return nullptr;
    try {
        LayoutNode* hit = hitTest(static_cast<LayoutNode*>(doc->root), x, y);
        return static_cast<hl_node*>(hit);
    } catch (...) {
        return nullptr;
    }
}

HTMLAYOUT_API bool hl_parse_color(const char* css_color, hl_color* out) {
    if (!css_color || !out) return false;
    try {
        Color c;
        if (!tryParseColor(std::string(css_color), c)) return false;
        out->r = c.r;
        out->g = c.g;
        out->b = c.b;
        out->a = c.a;
        return true;
    } catch (...) {
        return false;
    }
}

} // extern "C"
