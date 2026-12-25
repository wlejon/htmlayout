// MathML: the operator dictionary, the mathematical alphabets, the style an
// element takes from its place, and the layout of fractions, scripts, limits,
// radicals, tables and stretched operators, with a font double whose glyphs
// and MATH table are made up of round numbers.

#include "test_math.h"
#include "css/cascade.h"
#include "css/font_features.h"
#include "css/mathml.h"
#include "layout/box.h"
#include "layout/math/math_chars.h"
#include "layout/math/math_font.h"
#include "layout/math/math_operators.h"
#include "test_helpers.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace htmlayout::layout;
using htmlayout::css::ComputedStyle;

namespace {

bool near(float a, float b) { return std::fabs(a - b) < 0.05f; }

// Every glyph is its character, 0.5em wide and 0.7em above the baseline by
// 0.2em below. A parenthesis grows once to 2em, and past that is assembled
// from two ends and an extender of 0.5em each.
class DoubleFont final : public math::MathFont {
public:
    explicit DoubleFont(float em) : em_(em) {}
    static constexpr uint32_t kTall = 0x100000, kEnd = 0x100001, kExtender = 0x100002, kFlat = 0x100003;

    bool hasMath() const override { return true; }
    float constant(math::Constant c) const override { return math::fallbackConstant(c, em_, em_ / 2, em_ / 20); }
    uint32_t glyph(char32_t c) const override { return static_cast<uint32_t>(c); }
    uint32_t alternate(char32_t c, const char* feature, uint32_t) const override {
        return std::string_view(feature) == "flac" ? kFlat : glyph(c);
    }
    math::GlyphInk ink(uint32_t glyph) const override {
        if (glyph == kTall) return {em_ / 2, 0, em_ / 2, 1.5f * em_, 0.5f * em_};
        if (glyph == kEnd || glyph == kExtender) return {em_ / 2, 0, em_ / 2, 0.5f * em_, 0};
        return {em_ / 2, 0, em_ / 2, 0.7f * em_, 0.2f * em_};
    }
    float italicCorrection(uint32_t) const override { return 0; }
    float topAccent(uint32_t) const override { return em_ / 4; }
    float kern(uint32_t, math::Corner, float) const override { return 0; }
    std::vector<math::Variant> variants(uint32_t glyph, bool vertical) const override {
        if (!vertical || (glyph != '(' && glyph != ')')) return {};
        return {{glyph, 0.9f * em_}, {kTall, 2 * em_}};
    }
    math::Assembly assembly(uint32_t glyph, bool vertical) const override {
        math::Assembly a;
        if (!vertical || (glyph != '(' && glyph != ')')) return a;
        const float half = em_ / 2;
        a.parts = {{kEnd, 0, half, half, false}, {kExtender, half, half, half, true}, {kEnd, half, 0, half, false}};
        return a;
    }

private:
    float em_;
};

struct MathMetrics : TextMetrics {
    float measureWidth(std::string_view text, std::string_view, float size, std::string_view) override {
        return static_cast<float>(math::decodeUtf8(text).size()) * size / 2;
    }
    float lineHeight(std::string_view, float size, std::string_view) override { return size * 1.2f; }
    std::shared_ptr<const math::MathFont> mathFont(std::string_view, float size, std::string_view) override {
        return fonts ? std::make_shared<DoubleFont>(size) : nullptr;
    }
    bool fonts = true;
};

struct Node : LayoutNode {
    std::string tag, text;
    bool isText = false;
    Node* up = nullptr;
    std::vector<LayoutNode*> kids;
    std::vector<std::pair<std::string, std::string>> attributes;
    ComputedStyle style;

    std::string_view tagName() const override { return tag; }
    bool isTextNode() const override { return isText; }
    std::string_view textContent() const override { return text; }
    LayoutNode* parent() const override { return up; }
    std::span<LayoutNode* const> children() const override { return kids; }
    const ComputedStyle& computedStyle() const override { return isText && up ? up->style : style; }
    std::string_view attribute(std::string_view name) const override {
        for (const auto& [n, v] : attributes)
            if (n == name) return v;
        return {};
    }
    Node* at(size_t i) { return static_cast<Node*>(kids[i]); }
    const Rect& rect() const { return box.contentRect; }
};

// Formulas as nested calls: t("mfrac", {t("mi", "a"), t("mn", "2")}).
struct Formula {
    std::vector<std::unique_ptr<Node>> nodes;
    MathMetrics metrics;

    Node* make(const char* tag, float size) {
        nodes.push_back(std::make_unique<Node>());
        Node* n = nodes.back().get();
        n->tag = tag;
        n->style["display"] = "block math";
        n->style["font-size"] = std::to_string(size) + "px";
        return n;
    }
    Node* t(const char* tag, const char* text, float size = 20) {
        Node* n = make(tag, size);
        nodes.push_back(std::make_unique<Node>());
        Node* child = nodes.back().get();
        child->isText = true;
        child->text = text;
        child->up = n;
        n->kids.push_back(child);
        return n;
    }
    Node* t(const char* tag, std::vector<Node*> children, float size = 20) {
        Node* n = make(tag, size);
        for (Node* child : children) {
            child->up = n;
            n->kids.push_back(child);
        }
        return n;
    }
    // In a block 400px wide.
    Node* lay(std::vector<Node*> children, const char* display) {
        Node* m = t("math", std::move(children));
        m->style["display"] = display;
        Node* block = t("div", std::vector<Node*>{m});
        block->style["display"] = "block";
        layoutTree(block, 400, metrics);
        return m;
    }
};

void testDictionary() {
    using namespace math;
    check(near(operatorEntry('+', Form::Infix).lspace, 4.0f / 18), "math: + between two is spaced as a sum");
    check(operatorEntry('+', Form::Prefix).lspace == 0, "math: + before one is not");
    check(near(operatorEntry('=', Form::Infix).rspace, 5.0f / 18), "math: a relation");
    check(operatorEntry('(', Form::Infix).fence && operatorEntry('(', Form::Prefix).stretchy, "math: a fence in any form");
    const OperatorEntry sum = operatorEntry(0x2211, Form::Infix), integral = operatorEntry(0x222B, Form::Infix);
    check(sum.largeop && sum.movablelimits, "math: a sum is large and moves its limits");
    check(integral.largeop && !integral.movablelimits, "math: an integral keeps them");
    check(stretchesHorizontally(0x2192) && !stretchesHorizontally(0x2191) && !stretchesHorizontally('('),
          "math: which way an operator grows");
    check(near(operatorEntry('&', '&', Form::Infix).lspace, 4.0f / 18) &&
              operatorEntry('+', '+', Form::Postfix).lspace == 0 &&
              near(operatorEntry(':', '=', Form::Infix).rspace, 5.0f / 18),
          "math: operators of two characters");
    check(near(operatorEntry(0x00F7, Form::Infix).rspace, 4.0f / 18) && operatorEntry(0x2234, Form::Infix).lspace == 0 &&
              !operatorEntry('|', Form::Infix).stretchy && operatorEntry('|', Form::Prefix).stretchy &&
              operatorEntry(0x279C, Form::Infix).stretchy && !operatorEntry(0x2196, Form::Infix).stretchy,
          "math: operators as the dictionary has them");
    check(mathVariant('x', "italic") == 0x1D465 && mathVariant('h', "italic") == 0x210E, "math: italic letters");
    check(mathVariant('R', "double-struck") == 0x211D && mathVariant('7', "bold") == 0x1D7D5, "math: other alphabets");
    check(mathVariant(0x03B1, "italic") == 0x1D6FC && mathVariant('+', "bold") == '+', "math: Greek, and what has no variant");
}

void testHints() {
    using namespace htmlayout::css;
    MockElement frac, num, den, sup, base, script;
    frac.tag = "MFRAC";
    num.tag = "mi";
    den.tag = "mi";
    frac.addChild(&num);
    frac.addChild(&den);
    sup.tag = "msup";
    base.tag = "mi";
    script.tag = "mn";
    script.attrs["displaystyle"] = "true";
    script.attrs["scriptlevel"] = "0";
    sup.addChild(&base);
    sup.addChild(&script);
    Cascade cascade;
    auto d = cascade.resolve(den);
    check(d["math-depth"] == "auto-add" && d["math-style"] == "compact" && d["math-shift"] == "compact",
          "math: a denominator's place gives it its style");
    auto s = cascade.resolve(script);
    check(s["math-depth"] == "0" && s["math-style"] == "normal", "math: attributes win over the place");
    check(cascade.resolve(base).count("math-depth") == 0, "math: a base takes nothing");
    check(resolveMathDepth("auto-add", 1, true) == 2 && resolveMathDepth("auto-add", 1, false) == 1 &&
              resolveMathDepth("add(-1)", 3, true) == 2 && resolveMathDepth("4", 1, true) == 4,
          "math: math-depth computes");
    check(near(mathDepthScale(0, 2), 0.5041f), "math: two levels down");
    check(internFontFeatures("", "", "", "", "0").empty() && internFontFeatures("", "", "", "", "1") == "ssty=1" &&
              internFontFeatures("tabular-nums", "\"liga\" 0", "", "", "3") == "liga=0,ssty=2,tnum=1" &&
              internFontFeatures("", "\"ssty\" 0", "", "", "1") == "ssty=0",
          "math: scripts ask for the font's forms for them");
}

void testLayout() {
    {
        Formula f;
        Node* num = f.t("mn", "1");
        Node* den = f.t("mn", "22");
        Node* frac = f.t("mfrac", {num, den});
        Node* m = f.lay({frac}, "math");
        check(near(m->rect().width, 20), "math: inline math is as wide as its content");
        check(near(num->rect().x, 5) && near(den->rect().x, 0), "math: the numerator is centred");
        check(num->rect().y + num->rect().height < den->rect().y, "math: over the denominator");
        check(frac->box.math && frac->box.math->rules.size() == 1, "math: with a bar");
        const Rect bar = frac->box.math->rules[0];
        check(bar.y > num->rect().y + num->rect().height && bar.y + bar.height < den->rect().y, "math: between them");
        check(near(bar.y + bar.height / 2, frac->box.baselineOffset - 5), "math: on the axis");
        check(m->box.baselineOffset > 0 && m->box.baselineOffset < m->rect().height, "math: a baseline inside the box");
        check(near(num->at(0)->box.textRuns.at(0).width, 10), "math: its text is a run");
    }
    {
        Formula f;
        Node* sup = f.t("mn", "2", 14);
        Node* base = f.t("mi", "x");
        base->style["text-transform"] = "math-auto";
        Node* m = f.lay({f.t("msup", {base, sup})}, "block math");
        check(near(m->rect().width, 400), "math: block math fills its line");
        check(m->at(0)->rect().x > 180 && m->at(0)->rect().x < 200, "math: with its content centred");
        check(near(sup->rect().x, 10), "math: a script is after its base");
        check(sup->rect().y < base->rect().y, "math: and above it");
        check(base->at(0)->box.textRuns.at(0).text == "\xF0\x9D\x91\xA5", "math: a letter alone is italic");
    }
    {
        Formula f;
        Node* plus = f.t("mo", "+");
        Node* right = f.t("mi", "b");
        Node* m = f.lay({f.t("mi", "a"), plus, right}, "math");
        check(near(plus->rect().x, 10 + 20 * 4.0f / 18) && near(right->rect().x, 20 + 20 * 8.0f / 18),
              "math: an operator is spaced from both sides");
        check(near(m->rect().width, 30 + 20 * 8.0f / 18), "math: which counts in the width");
    }
    {
        Formula f;
        Node* plus = f.t("mo", "+");
        Node* right = f.t("mi", "b");
        f.lay({f.t("mi", "a"), f.t("mrow", {plus}), right}, "math");
        check(near(plus->rect().x, 0) && near(right->rect().x, 20 + 20 * 8.0f / 18),
              "math: the row around an embellished operator spaces it, once");
    }
    {
        Formula f;
        Node* num = f.t("mn", "1");
        Node* frac = f.t("mfrac", {num, f.t("mn", "2")});
        frac->style["width"] = "50px";
        Node* m = f.lay({frac}, "math");
        check(near(m->rect().width, 50) && near(num->rect().x, 20), "math: a fraction is centred in a width it is given");
    }
    {
        Formula f;
        Node* unknown = f.t("mfenced", {f.t("mi", "a"), f.t("mi", "b")});
        Node* m = f.lay({unknown}, "math");
        check(near(m->rect().width, 20) && near(unknown->at(1)->rect().x, 10), "math: an unknown element is a row");
    }
    {
        // The content is 1.5em or 6em tall: one large form, or an assembly.
        for (const float height : {15.0f, 60.0f}) {
            Formula f;
            Node* open = f.t("mo", "(");
            Node* tall = f.t("mspace", std::vector<Node*>{});
            tall->attributes = {{"width", "10px"}, {"height", std::to_string(height) + "px"},
                                {"depth", std::to_string(height) + "px"}};
            f.lay({open, tall, f.t("mo", ")")}, "math");
            const auto& paint = open->box.math;
            check(paint && (height < 30 ? paint->glyphs.size() == 1 : paint->glyphs.size() > 3),
                  "math: a fence grows by a form or in pieces");
            check(open->rect().height >= 0.85f * 2 * height && open->rect().height < 2.8f * height,
                  "math: to the height of its row");
            check(open->at(0)->box.textRuns.size() == 1 && open->at(0)->box.textRuns[0].text.empty(),
                  "math: and is not drawn as text too");
        }
    }
    {
        Formula f;
        Node* sum = f.t("mo", "\xE2\x88\x91");
        Node* under = f.t("mi", "i", 14);
        Node* limits = f.t("munder", {sum, under});
        f.lay({limits}, "math");
        check(under->rect().y > sum->rect().y + sum->rect().height, "math: a limit goes beneath a sum");
        for (Node* n : {sum, limits}) n->style["math-style"] = "compact";
        markSubtreeDirty(limits->up->up);
        layoutTree(limits->up->up, 400, f.metrics);
        check(under->rect().x >= sum->rect().x + sum->rect().width, "math: and beside it in a line of text");
    }
    {
        Formula f;
        Node *i = f.t("mi", "i"), *hat = f.t("mo", "^"), *flat = f.t("mo", "^");
        Node* tall = f.t("mspace", std::vector<Node*>{});
        tall->attributes = {{"width", "10px"}, {"height", "20px"}};
        f.lay({f.t("mover", {i, hat}), f.t("mover", {tall, flat})}, "math");
        check(i->at(0)->box.textRuns.at(0).text == "\xC4\xB1", "math: an i gives its dot up to an accent");
        check(!hat->box.math && flat->box.math && flat->box.math->glyphs.size() == 1 &&
                  flat->box.math->glyphs[0].id == DoubleFont::kFlat,
              "math: over a tall base an accent is the font's flat one");
    }
    {
        Formula f;
        f.metrics.fonts = false;
        Node* inside = f.t("mi", "x");
        Node* root = f.t("msqrt", {inside});
        f.lay({root}, "math");
        check(root->box.math && root->box.math->lines.size() == 3 && root->box.math->rules.size() == 1,
              "math: a radical is drawn without a font for it");
        check(inside->rect().x > 0 && near(root->box.math->rules[0].width, inside->rect().width),
              "math: its bar covers what is inside");
    }
    {
        Formula f;
        Node *a = f.t("mtd", {f.t("mn", "1")}), *b = f.t("mtd", {f.t("mn", "222")});
        Node *c = f.t("mtd", {f.t("mn", "333")}), *d = f.t("mtd", {f.t("mn", "4")});
        Node* second = f.t("mtr", {c, d});
        Node* table = f.t("mtable", {f.t("mtr", {a, b}), second});
        table->attributes = {{"columnspacing", "10px"}, {"columnalign", "left right"}, {"columnlines", "solid"}};
        Node* m = f.lay({table}, "math");
        check(near(m->rect().width, 70), "math: columns are as wide as their widest cell");
        check(near(a->at(0)->rect().x, 0) && near(d->at(0)->rect().x, 20), "math: cells align in their columns");
        check(second->rect().y > 0 && near(c->rect().y, d->rect().y), "math: rows follow one another");
        check(table->box.math && table->box.math->rules.size() == 1, "math: a line between columns");
        table->style["direction"] = "rtl";
        for (Node* n : {a, b, c, d}) n->style["direction"] = "rtl";
        markSubtreeDirty(m->up);
        layoutTree(m->up, 400, f.metrics);
        check(near(a->rect().x, 40) && near(b->rect().x, 0), "math: right to left the first column is on the right");
    }
    {
        Formula f;
        Node* hidden = f.t("annotation", "x^2");
        hidden->style["display"] = "none";
        Node* shown = f.t("mi", "x");
        Node* m = f.lay({f.t("semantics", {shown, hidden})}, "math");
        check(near(m->rect().width, 10) && hidden->rect().width == 0, "math: an annotation is not shown");
    }
}

}  // namespace

void testMath() {
    printf("--- MathML ---\n");
    testDictionary();
    testHints();
    testLayout();
}
