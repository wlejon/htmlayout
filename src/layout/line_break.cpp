#include "layout/line_break.h"

#include "layout/text_breaks.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <utility>

namespace htmlayout::layout {

namespace {

using C = LineClass;

#include "layout/line_break_data.inc"

using Plane = std::array<LineClass, 0x10000>;

const Plane& firstPlane() {
    static const std::unique_ptr<const Plane> table = [] {
        auto t = std::make_unique<Plane>();
        const size_t n = std::size(kClassRuns);
        for (size_t i = 0; i < n && kClassRuns[i].from < 0x10000; ++i) {
            const uint32_t end = i + 1 < n ? std::min<uint32_t>(kClassRuns[i + 1].from, 0x10000) : 0x10000;
            std::fill(t->begin() + kClassRuns[i].from, t->begin() + end, kClassRuns[i].cls);
        }
        return std::unique_ptr<const Plane>(std::move(t));
    }();
    return *table;
}

bool among(LineClass c, std::initializer_list<LineClass> list) {
    for (const LineClass l : list)
        if (l == c) return true;
    return false;
}

bool isLetter(LineClass c) { return c == C::AL || c == C::HL; }
bool isPicture(LineClass c) { return c == C::ID || c == C::EB || c == C::EM; }
bool isHangul(LineClass c) { return among(c, {C::JL, C::JV, C::JT, C::H2, C::H3}); }
bool isHardBreak(LineClass c) { return among(c, {C::BK, C::CR, C::LF, C::NL}); }

bool isInitialQuote(uint32_t cp) {
    return std::binary_search(std::begin(kInitialQuotes), std::end(kInitialQuotes), cp);
}

bool isFinalQuote(uint32_t cp) { return std::binary_search(std::begin(kFinalQuotes), std::end(kFinalQuotes), cp); }

// The marks `loose` lets a line of Chinese or Japanese start with.
bool isCentred(uint32_t cp) {
    switch (cp) {
        case 0x30FB: case 0xFF1A: case 0xFF1B: case 0xFF65: case 0x203C: case 0x2047: case 0x2048: case 0x2049:
        case 0xFF01: case 0xFF1F:
            return true;
        default: return false;
    }
}

bool isIterationMark(uint32_t cp) {
    return cp == 0x3005 || cp == 0x303B || cp == 0x309D || cp == 0x309E || cp == 0x30FD || cp == 0x30FE;
}

// The prefixes and suffixes of numbers whose width is ambiguous or wide.
bool isWideAffix(uint32_t cp) {
    switch (cp) {
        case 0xB0: case 0x2030: case 0x2032: case 0x2033: case 0x2035: case 0x2103: case 0x2109: case 0xFE6A:
        case 0xFF05: case 0xFFE0:
        case 0xB1: case 0x20AC: case 0x2116: case 0xFE69: case 0xFF04: case 0xFFE1: case 0xFFE5: case 0xFFE6:
            return true;
        default: return false;
    }
}

bool isAsciiAlnum(uint32_t cp) {
    return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
}

}  // namespace

LineClass lineClassOf(uint32_t cp) {
    if (cp < 0x10000) return firstPlane()[cp];
    const auto* it = std::upper_bound(std::begin(kClassRuns), std::end(kClassRuns), cp,
                                      [](uint32_t v, const auto& run) { return v < run.from; });
    return std::prev(it)->cls;
}

bool isEastAsianWide(uint32_t cp) {
    if (cp < 0x1100) return false;
    const auto* it = std::upper_bound(std::begin(kWide), std::end(kWide), cp,
                                      [](uint32_t v, const auto& run) { return v < run.lo; });
    return it != std::begin(kWide) && cp <= std::prev(it)->hi;
}

LineClass LineBreaker::classFor(uint32_t cp) const {
    LineClass c = lineClassOf(cp);
    if (c == C::CJ) c = style_.strictness == LineBreakStyle::Strict ? C::NS : C::ID;
    if (style_.strictness == LineBreakStyle::Loose && isIterationMark(cp)) c = C::ID;
    if (style_.breakAll && (isLetter(c) || c == C::NU)) return C::ID;
    if (style_.keepAll && (isHangul(c) || (c == C::ID && isIdeographic(cp)))) return C::AL;
    if (style_.keepHangul && isHangul(c)) return C::AL;
    return c;
}

bool LineBreaker::between(LineClass c, uint32_t cp, uint32_t next) const {
    const LineClass p = prev_;
    if (!spaces_) {
        if (p == C::CR && c == C::LF) return false;
        if (isHardBreak(p)) return true;
    }
    if (isHardBreak(c) || c == C::SP || c == C::ZW) return false;
    if (p == C::ZW) return true;
    if (joiner_) return false;
    if (c == C::WJ) return false;
    if (!spaces_ && (p == C::WJ || p == C::GL)) return false;
    if (c == C::GL && !spaces_ && p != C::BA && p != C::HY) return false;

    // What CSS Text says of some characters before the general rules.
    const bool loose = style_.strictness == LineBreakStyle::Loose;
    if (!spaces_ && isPicture(p)) {
        if (loose && (cp == 0x2010 || cp == 0x2013)) return true;
        if (loose && c == C::IN) return true;
        if (style_.cjkLang) {
            if (loose && (isCentred(cp) || isWideAffix(cp))) return true;
            if (!loose && c == C::PR && isWideAffix(cp)) return false;
            if (style_.strictness != LineBreakStyle::Strict && (cp == 0x301C || cp == 0x30A0)) return true;
        }
    }
    if (loose && p == C::IN && c == C::IN) return true;

    if (among(c, {C::CL, C::CP, C::EX, C::SY})) return false;
    if (p == C::OP || opensQuote_) return false;
    if (c == C::QU && isFinalQuote(cp)) {
        const LineClass n = next ? lineClassOf(next) : C::BK;
        if (isHardBreak(n) || among(n, {C::SP, C::GL, C::WJ, C::CL, C::QU, C::CP, C::EX, C::IS, C::SY, C::ZW}))
            return false;
    }
    if (c == C::IS && !(spaces_ && next && lineClassOf(next) == C::NU)) return false;
    if ((p == C::CL || p == C::CP) && c == C::NS) return false;
    if (p == C::B2 && c == C::B2) return false;
    if (spaces_) return true;

    // Quotation marks hold on to both sides, but between wide characters only
    // to the side they quote.
    if (c == C::QU && !(isInitialQuote(cp) && isEastAsianWide(prevCp_) && isEastAsianWide(next))) return false;
    if (p == C::QU && !(isFinalQuote(prevCp_) && isEastAsianWide(cp) && two_ && isEastAsianWide(prev2Cp_))) return false;
    if (p == C::CB || c == C::CB) return true;

    // Between two characters of ASCII a line breaks after a hyphen, a question
    // mark and a bar, and nowhere else: addresses and paths stay whole.
    if (cp < 0x80 && prevCp_ < 0x80 && !style_.breakAll) {
        if (c == C::BA || c == C::HY) return false;
        // A hyphen before a digit may be a minus sign, unless a word leads to it.
        if (p == C::HY) {
            if (cp >= '0' && cp <= '9') return two_ && isAsciiAlnum(prev2Cp_);
            return two_ && prev2Cp_ != '-' && (isAsciiAlnum(cp) || c == C::OP);
        }
        return (prevCp_ == '?' || prevCp_ == '|') && isAsciiAlnum(cp);
    }
    // A hyphen that begins a word.
    if ((p == C::HY || prevCp_ == 0x2010) && c == C::AL &&
        (!two_ || isHardBreak(prev2_) || among(prev2_, {C::ZW, C::CB, C::GL})))
        return false;
    if (c == C::BA || c == C::HY || c == C::NS || p == C::BB) return false;
    if (two_ && prev2_ == C::HL && (p == C::HY || p == C::BA) && c != C::HL && !isEastAsianWide(prevCp_)) return false;
    if (p == C::SY && c == C::HL) return false;
    if (c == C::IN) return false;
    if ((isLetter(p) && c == C::NU) || (p == C::NU && isLetter(c))) return false;
    if ((p == C::PR && isPicture(c)) || (isPicture(p) && c == C::PO)) return false;
    if ((among(p, {C::PR, C::PO}) && isLetter(c)) || (isLetter(p) && among(c, {C::PR, C::PO}))) return false;
    if ((number_ || numberClosed_) && among(c, {C::PO, C::PR})) return false;
    if (c == C::NU && (among(p, {C::PO, C::PR, C::HY, C::NU, C::IS}) || (p == C::SY && number_))) return false;
    if (among(p, {C::PO, C::PR}) && c == C::OP && next && lineClassOf(next) == C::NU) return false;
    if (p == C::JL && among(c, {C::JL, C::JV, C::H2, C::H3})) return false;
    if (among(p, {C::JV, C::H2}) && among(c, {C::JV, C::JT})) return false;
    if (among(p, {C::JT, C::H3}) && c == C::JT) return false;
    if ((isHangul(p) && c == C::PO) || (p == C::PR && isHangul(c))) return false;
    if (isLetter(p) && isLetter(c)) return false;
    if (p == C::IS && isLetter(c)) return false;
    if ((isLetter(p) || p == C::NU) && c == C::OP && !isEastAsianWide(cp)) return false;
    if (p == C::CP && !isEastAsianWide(prevCp_) && (isLetter(c) || c == C::NU)) return false;
    if (p == C::RI && c == C::RI) return !oddFlags_;
    if (p == C::EB && c == C::EM) return false;
    return true;
}

void LineBreaker::take(LineClass c, uint32_t cp) {
    if (c == C::SP) {
        spaces_ = true;
        joiner_ = false;
        return;
    }
    const bool begins = !any_ || spaces_ || isHardBreak(prev_) || among(prev_, {C::ZW, C::OP, C::QU, C::GL});
    opensQuote_ = c == C::QU && begins && isInitialQuote(cp);
    numberClosed_ = number_ && !spaces_ && (c == C::CL || c == C::CP);
    number_ = c == C::NU || (number_ && !spaces_ && (c == C::SY || c == C::IS));
    oddFlags_ = c == C::RI && !(any_ && prev_ == C::RI && !spaces_ && oddFlags_);
    two_ = any_ && !spaces_;
    prev2_ = prev_;
    prev2Cp_ = prevCp_;
    prev_ = c;
    prevCp_ = cp;
    spaces_ = joiner_ = false;
    any_ = true;
}

bool LineBreaker::breaksBefore(uint32_t cp, uint32_t next) {
    LineClass c = classFor(cp);
    if (c == C::CM || c == C::ZWJ) {
        const bool attaches = any_ && !spaces_ && !isHardBreak(prev_) && prev_ != C::ZW;
        if (attaches) {
            joiner_ = c == C::ZWJ;
            return false;
        }
        const bool joins = c == C::ZWJ;
        const bool breaks = any_ && between(C::AL, cp, next);
        take(C::AL, cp);
        joiner_ = joins;
        return breaks;
    }
    const bool breaks = any_ && between(c, cp, next);
    take(c, cp);
    any_ = true;
    return breaks;
}

}  // namespace htmlayout::layout
