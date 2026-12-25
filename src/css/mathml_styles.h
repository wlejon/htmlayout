#pragma once
// MathML's user agent style sheet (MathML Core, appendix A), as a string
// literal for a sheet to hold among its own. What the specification says of an
// element by its place in its parent (`mfrac > *`) is in mathml.cpp, which
// reads the place instead of making a rule every element is tested against.
// Tables have CSS's displays and are still laid out by mathematical layout.

#define HTMLAYOUT_MATHML_STYLES \
    "math { direction: ltr; text-indent: 0; letter-spacing: normal; line-height: normal; word-spacing: normal;" \
    " font-family: math; font-size: inherit; font-style: normal; font-weight: normal; text-transform: none;" \
    " display: math; math-shift: normal; math-style: compact; math-depth: 0; writing-mode: horizontal-tb !important; }\n" \
    "math[display=\"block\"], math[mode=\"display\"] { display: block math; math-style: normal; }\n" \
    "math[display=\"inline\"] { display: math; math-style: compact; }\n" \
    "mrow, mi, mn, mo, mtext, ms, mspace, mfrac, msqrt, mroot, msub, msup, msubsup, munder, mover, munderover," \
    " mmultiscripts, mprescripts, none, mtable, mtr, mlabeledtr, mtd, mstyle, mpadded, mphantom, merror," \
    " semantics, maction, menclose { display: block math; font-size: math; writing-mode: horizontal-tb !important; }\n" \
    "annotation, annotation-xml { display: none; }\n" \
    "mi { text-transform: math-auto; }\n" \
    "mfrac { padding-left: 1px; padding-right: 1px; }\n" \
    "msqrt, mroot { math-shift: compact; }\n" \
    "mphantom { visibility: hidden; }\n" \
    "merror { border: 1px solid red; background-color: lightyellow; }\n" \
    "mtable { display: inline-table; math-style: compact; }\n" \
    "mtr, mlabeledtr { display: table-row; }\n" \
    "mtd { display: table-cell; padding: 0.5ex 0.4em; text-align: center; }\n"
