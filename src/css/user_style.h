#pragma once

// The viewer's adjustments over every element's computed style: what a
// reader asks of any page, applied after the page's own cascade. Text larger
// (absolute font sizes scaled; relative ones follow their parent), a minimum
// size, a font of their choosing, wider line, letter, word and paragraph
// spacing (WCAG 2.2 §1.4.12's text spacing), and forced colours, a palette
// that replaces the page's (CSS Color Adjust 1 §3; an element with
// `forced-color-adjust: none` keeps its own).

#include <string>
#include <string_view>

namespace htmlayout::css {

class ComputedStyle;

struct UserStyle {
    float textScale = 1.0f;          // absolute font sizes times this
    float minFontPx = 0.0f;          // no font smaller than this (0: none)
    std::string fontFamily;          // put ahead of the page's (monospace text keeps its own)
    float lineHeight = 0.0f;         // line-height at least this times the font size (0: the page's)
    float letterSpacingEm = 0.0f;    // at least this, in em
    float wordSpacingEm = 0.0f;
    float paragraphSpacingEm = 0.0f; // a <p>'s bottom margin at least this, in em

    bool forcedColors = false;
    std::string canvas = "#000000";
    std::string canvasText = "#ffffff";
    std::string linkText = "#ffff00";
    std::string buttonFace = "#000000";
    std::string buttonText = "#ffffff";
    std::string highlight = "#1aebff";
    // The root's background is the canvas even when the page paints none.
    // False for a document drawn over another, whose clear root lets what is
    // beneath show (only a background it paints becomes the canvas).
    bool canvasRoot = true;

    // The viewer's accent colour (empty: the page's own): accent-color auto
    // and the AccentColor / AccentColorText system colours become it.
    std::string accent;

    bool active() const {
        return textScale != 1.0f || minFontPx > 0.0f || !fontFamily.empty() || lineHeight > 0.0f ||
               letterSpacingEm > 0.0f || wordSpacingEm > 0.0f || paragraphSpacingEm > 0.0f || forcedColors ||
               !accent.empty();
    }
    bool operator==(const UserStyle& o) const {
        return textScale == o.textScale && minFontPx == o.minFontPx && fontFamily == o.fontFamily &&
               lineHeight == o.lineHeight && letterSpacingEm == o.letterSpacingEm &&
               wordSpacingEm == o.wordSpacingEm && paragraphSpacingEm == o.paragraphSpacingEm &&
               forcedColors == o.forcedColors && canvas == o.canvas && canvasText == o.canvasText &&
               linkText == o.linkText && buttonFace == o.buttonFace && buttonText == o.buttonText &&
               highlight == o.highlight && canvasRoot == o.canvasRoot && accent == o.accent;
    }
    bool operator!=(const UserStyle& o) const { return !(*this == o); }
};

/// Apply `u` to an element's computed style. `fontSizeHere`: the element's
/// font-size was set on it (declared, or materialized from a keyword), not
/// inherited, so an absolute one is scaled here and only here.
void applyUserStyle(ComputedStyle& style, const ComputedStyle* parentStyle, bool fontSizeHere,
                    std::string_view tagName, const UserStyle& u);

} // namespace htmlayout::css
