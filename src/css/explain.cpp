// Cascade::explain: where an element's value of one property comes from, and
// what it beat. Beside resolveMatched(), which keeps none of that.
#include "css/cascade.h"
#include "css/cascade_internal.h"
#include "css/logical.h"
#include "css/properties.h"
#include "css/value_functions.h"

#include <algorithm>

namespace htmlayout::css {

namespace {

struct Found {
    ExplainedDeclaration d;
    // What cascadeStep() reads.
    bool important;
    uint32_t specificity;
    size_t order;
    int layerOrder;
    Origin origin;
};

}  // namespace

std::vector<ExplainedDeclaration> Cascade::explain(const ElementRef& elem, const std::string& property,
                                                   const std::string& inlineStyle, const ComputedStyle& computed,
                                                   const ComputedStyle* parentStyle) const {
    const FlowSides flow = flowSides(computed);
    std::vector<Found> found;

    // Whether `decl` says anything of the property, and what.
    const auto add = [&](const Declaration& decl, uint32_t specificity, size_t order, int layerRank, Origin origin,
                         ExplainedDeclaration d) {
        d.property = decl.property;
        d.value = d.gives = decl.value;
        if (decl.property != property) {
            if (!isShorthandProperty(decl.property)) return;
            std::string value = decl.value;
            if (hasValueFunctions(value)) {
                bool invalid = false;
                value = resolveValueFunctions(value, {computed, parentStyle, &elem, this, decl.property}, invalid);
                if (invalid) value = "unset";
            }
            bool says = false;
            for (const ExpandedDecl& e : expandDeclaration(decl.property, value, flow)) {
                if (e.property != property) continue;
                says = true;
                d.gives = e.value;
            }
            if (!says) return;
        }
        d.important = decl.important;
        d.origin = origin;
        d.specificity = specificity;
        d.line = decl.line == 0 ? 0 : d.line + decl.line - 1;
        if (decl.problem == DeclarationProblem::BadValue) d.lost = "invalid";
        found.push_back({std::move(d), decl.important, specificity, order, layerRank, origin});
    };

    std::vector<std::pair<std::string_view, std::string_view>> attrs;
    collectPresentationAttrs(elem, attrs);
    for (const auto& [name, value] : attrs) {
        ExplainedDeclaration d;
        d.from = ExplainedDeclaration::From::Attribute;
        add({std::string(name), std::string(value), false}, 0, 0, -1, Origin::Author, std::move(d));
    }
    std::vector<uint32_t> rules;
    matchRules(elem, parentStyle, /*startingStyle=*/false, rules);
    size_t position = 0;
    for (const uint32_t i : rules) {
        const ScopedRule& rule = rules_[i];
        ++position;
        for (const Declaration& decl : rule.declarations) {
            ExplainedDeclaration d;
            d.selector = rule.selector.raw;
            d.file = sheets_[rule.sheet].file;
            d.line = sheets_[rule.sheet].firstLine;
            if (rule.layerOrder >= 0) {
                // An anonymous layer's generated name is nobody's to read.
                d.layer = layerNames_[static_cast<size_t>(rule.layerOrder)];
                if (const size_t nul = d.layer.find('\0'); nul != std::string::npos) d.layer.replace(nul, std::string::npos, "(anonymous)");
            }
            add(decl, rule.selector.specificity, position,
                rule.layerOrder < 0 ? -1 : layerRanks_[static_cast<size_t>(rule.layerOrder)], rule.origin, std::move(d));
        }
    }
    for (const Declaration& decl : parseInlineStyle(inlineStyle)) {
        ExplainedDeclaration d;
        d.from = ExplainedDeclaration::From::Inline;
        add(decl, 0xFFFFFFFF, SIZE_MAX, -1, Origin::Author, std::move(d));
        if (!found.empty() && found.back().d.from == ExplainedDeclaration::From::Inline) {
            found.back().d.specificity = 0;
            found.back().d.line = 0;
        }
    }

    // The winner first.
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return cascadesBefore(a, b); });
    std::stable_partition(found.begin(), found.end(), [](const Found& f) { return !f.d.lost.empty(); });
    std::reverse(found.begin(), found.end());

    std::vector<ExplainedDeclaration> out;
    for (Found& f : found) {
        if (&f != &found.front() && f.d.lost.empty()) {
            const Found& winner = found.front();
            bool before = false;
            switch (cascadeStep(f, winner, before)) {
                case CascadeStep::Importance: f.d.lost = "importance"; break;
                case CascadeStep::Origin: f.d.lost = "origin"; break;
                case CascadeStep::Layer: f.d.lost = "layer"; break;
                case CascadeStep::Specificity:
                    f.d.lost = winner.d.from == ExplainedDeclaration::From::Inline ? "inline" : "specificity";
                    break;
                case CascadeStep::Order: f.d.lost = "order"; break;
            }
        }
        out.push_back(std::move(f.d));
    }
    return out;
}

}  // namespace htmlayout::css
