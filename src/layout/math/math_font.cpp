#include "layout/math/math_font.h"

namespace htmlayout::layout::math {

float fallbackConstant(Constant c, float em, float xHeight, float rule) {
    switch (c) {
    case Constant::DisplayOperatorMinHeight: return 1.4f * em;
    case Constant::AxisHeight: return xHeight / 2;
    case Constant::AccentBaseHeight: return xHeight;
    case Constant::FlattenedAccentBaseHeight: return 0.7f * em;
    case Constant::SubscriptShiftDown: return 0.2f * em;
    case Constant::SubscriptTopMax: return 0.8f * xHeight;
    case Constant::SubscriptBaselineDropMin: return 0;
    case Constant::SuperscriptShiftUp: return 0.4f * em;
    case Constant::SuperscriptShiftUpCramped: return 0.33f * em;
    case Constant::SuperscriptBottomMin: return 0.25f * xHeight;
    case Constant::SuperscriptBaselineDropMax: return 0.35f * em;
    case Constant::SubSuperscriptGapMin: return 4 * rule;
    case Constant::SuperscriptBottomMaxWithSubscript: return 0.8f * xHeight;
    case Constant::SpaceAfterScript: return em / 24;
    case Constant::UpperLimitGapMin: return 0.1f * em;
    case Constant::UpperLimitBaselineRiseMin: return 0.2f * em;
    case Constant::LowerLimitGapMin: return 0.1f * em;
    case Constant::LowerLimitBaselineDropMin: return 0.6f * em;
    case Constant::StackTopShiftUp: return 0.44f * em;
    case Constant::StackTopDisplayStyleShiftUp: return 0.68f * em;
    case Constant::StackBottomShiftDown: return 0.35f * em;
    case Constant::StackBottomDisplayStyleShiftDown: return 0.69f * em;
    case Constant::StackGapMin: return 3 * rule;
    case Constant::StackDisplayStyleGapMin: return 7 * rule;
    case Constant::StretchStackTopShiftUp: return 0;
    case Constant::StretchStackBottomShiftDown: return 0;
    case Constant::StretchStackGapAboveMin: return 0.1f * em;
    case Constant::StretchStackGapBelowMin: return 0.1f * em;
    case Constant::FractionNumeratorShiftUp: return 0.4f * em;
    case Constant::FractionNumeratorDisplayStyleShiftUp: return 0.68f * em;
    case Constant::FractionDenominatorShiftDown: return 0.35f * em;
    case Constant::FractionDenominatorDisplayStyleShiftDown: return 0.69f * em;
    case Constant::FractionNumeratorGapMin: return rule;
    case Constant::FractionNumDisplayStyleGapMin: return 3 * rule;
    case Constant::FractionRuleThickness: return rule;
    case Constant::FractionDenominatorGapMin: return rule;
    case Constant::FractionDenomDisplayStyleGapMin: return 3 * rule;
    case Constant::OverbarVerticalGap: return 3 * rule;
    case Constant::OverbarExtraAscender: return rule;
    case Constant::UnderbarVerticalGap: return 3 * rule;
    case Constant::UnderbarExtraDescender: return rule;
    case Constant::RadicalVerticalGap: return 1.25f * rule;
    case Constant::RadicalDisplayStyleVerticalGap: return rule + xHeight / 4;
    case Constant::RadicalRuleThickness: return rule;
    case Constant::RadicalExtraAscender: return rule;
    case Constant::RadicalKernBeforeDegree: return 5.0f / 18 * em;
    case Constant::RadicalKernAfterDegree: return -10.0f / 18 * em;
    case Constant::RadicalDegreeBottomRaisePercent: return 60;
    }
    return 0;
}

}  // namespace htmlayout::layout::math
