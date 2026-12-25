// Writes the character tables of src/layout from the Unicode Character Database:
//   bronze run scripts/gen-unicode-data.js <directory with the files below>
// LineBreak.txt, EastAsianWidth.txt, UnicodeData.txt, SpecialCasing.txt,
// PropList.txt and LineBreakTest.txt
// (https://www.unicode.org/Public/<version>/ucd/, the last under auxiliary/).
// Run from the root of htmlayout. It writes
//   src/layout/line_break_data.inc   line breaking classes, wide characters, quotation marks
//   src/layout/text_case_data.inc    capitals, small letters, and what words are made of
//   tests/line_break_cases.inc       a sample of LineBreakTest.txt

const dir = Bronze.args[Bronze.args.length - 1];
const read = (f) => Bronze.fs.readText(dir + '/' + f).split('\n');
const LAST = 0x110000;

const hex = (v) => '0x' + v.toString(16).toUpperCase();
function rows(items, per) {
    let s = '';
    for (let k = 0; k < items.length; k += per) s += '    ' + items.slice(k, k + per).join(', ') + ',\n';
    return s;
}

// Calls put(first, last, value) for the lines of a property file, those that
// speak of unassigned characters first.
function property(lines, put) {
    for (const pattern of [/^# @missing: ([0-9A-F]+)(?:\.\.([0-9A-F]+))?\s*; (\w+)/, /^([0-9A-F]+)(?:\.\.([0-9A-F]+))?\s*; (\w+)/])
        for (const l of lines) {
            const m = pattern.exec(l);
            if (m) put(parseInt(m[1], 16), parseInt(m[2] || m[1], 16), m[3]);
        }
}

// --- UnicodeData.txt ---------------------------------------------------------

const category = new Array(LAST).fill('Cn');
const upper = new Map(), lower = new Map(), title = new Map();
let rangeStart = -1;
for (const l of read('UnicodeData.txt')) {
    const f = l.trim().split(';');
    if (f.length < 15) continue;
    const cp = parseInt(f[0], 16);
    if (f[1].endsWith(', First>')) rangeStart = cp;
    const from = f[1].endsWith(', Last>') ? rangeStart : cp;
    for (let c = from; c <= cp; ++c) category[c] = f[2];
    if (f[12]) upper.set(cp, parseInt(f[12], 16));
    if (f[13]) lower.set(cp, parseInt(f[13], 16));
    if (f[14]) title.set(cp, parseInt(f[14], 16));
}

// --- Line breaking -----------------------------------------------------------

const breakLines = read('LineBreak.txt');
const version = /LineBreak-([\d.]+)\.txt/.exec(breakLines[0])[1];
const cls = new Array(LAST).fill('XX');
property(breakLines, (a, b, name) => cls.fill(name, a, b + 1));
// The classes the breaker does not tell apart: ambiguous, unknown and
// South-East Asian characters are letters, marks among the last are marks, and
// so it is with the aksaras.
for (let c = 0; c < LAST; ++c) {
    switch (cls[c]) {
        case 'SA': cls[c] = category[c] === 'Mn' || category[c] === 'Mc' ? 'CM' : 'AL'; break;
        case 'AI': case 'SG': case 'XX': case 'AK': case 'AP': case 'AS': cls[c] = 'AL'; break;
        case 'VF': case 'VI': cls[c] = 'CM'; break;
        default: break;
    }
}
const classRuns = [];
for (let c = 0; c < LAST; ++c) if (c === 0 || cls[c] !== cls[c - 1]) classRuns.push(`{${hex(c)}, C::${cls[c]}}`);

function runsOf(holds) {
    const out = [];
    for (let c = 0; c < LAST; ++c) {
        if (!holds(c)) continue;
        const from = c;
        while (c + 1 < LAST && holds(c + 1)) ++c;
        out.push(`{${hex(from)}, ${hex(c)}}`);
    }
    return out;
}

const wide = new Uint8Array(LAST);
property(read('EastAsianWidth.txt'), (a, b, name) => wide.fill(name === 'W' || name === 'F' || name === 'H' ? 1 : 0, a, b + 1));
const wideRuns = runsOf((c) => wide[c] === 1);
const quotes = (of) => {
    const out = [];
    for (let c = 0; c < LAST; ++c) if (cls[c] === 'QU' && category[c] === of) out.push(hex(c));
    return out;
};

const head = `// Unicode ${version}, written by scripts/gen-unicode-data.js.\n`;
Bronze.fs.writeText('src/layout/line_break_data.inc', `${head}
// The code points where the line breaking class changes, and to what.
constexpr struct { uint32_t from; LineClass cls; } kClassRuns[] = {
${rows(classRuns, 6)}};

// East Asian Width F, W and H.
constexpr struct { uint32_t lo, hi; } kWide[] = {
${rows(wideRuns, 6)}};

constexpr uint32_t kInitialQuotes[] = {
${rows(quotes('Pi'), 12)}};
constexpr uint32_t kFinalQuotes[] = {
${rows(quotes('Pf'), 12)}};
`);

// --- Case --------------------------------------------------------------------

// A map as runs of characters one or two apart that move by the same amount.
function caseRuns(map) {
    const keys = [...map.keys()].sort((a, b) => a - b);
    const out = [];
    for (let i = 0; i < keys.length;) {
        const lo = keys[i], by = map.get(lo) - lo;
        const fits = (k, step) => k < keys.length && keys[k] === keys[k - 1] + step && map.get(keys[k]) - keys[k] === by;
        const step = fits(i + 1, 1) ? 1 : fits(i + 1, 2) ? 2 : 1;
        let last = i;
        while (fits(last + 1, step)) ++last;
        out.push(`{${hex(lo)}, ${hex(keys[last])}, ${by}, ${step}}`);
        i = last + 1;
    }
    return out;
}

const several = [];
for (const l of read('SpecialCasing.txt')) {
    const f = l.split('#')[0].split(';').map((s) => s.trim());
    // Five fields: code, lower, title, upper, and nothing. A sixth is a condition.
    if (f.length !== 5 || !f[0]) continue;
    const list = (s) => s.split(/\s+/).map((h) => parseInt(h, 16));
    const t = list(f[2]), u = list(f[3]);
    if (t.length > 1 || u.length > 1) several.push({ cp: parseInt(f[0], 16), u, t });
}
several.sort((a, b) => a.cp - b.cp);
const severalRows = several.map(({ cp, u, t }) => `{${hex(cp)}, {${u.map(hex).join(', ')}}, {${t.map(hex).join(', ')}}}`);

const titleRows = [];
for (const cp of [...new Set([...title.keys(), ...upper.keys()])].sort((a, b) => a - b)) {
    const t = title.has(cp) ? title.get(cp) : cp, u = upper.has(cp) ? upper.get(cp) : cp;
    if (t !== u) titleRows.push(`{${hex(cp)}, ${hex(t)}}`);
}

const otherAlphabetic = new Uint8Array(LAST);
property(read('PropList.txt'), (a, b, name) => {
    if (name === 'Other_Alphabetic') otherAlphabetic.fill(1, a, b + 1);
});
const wordRuns = runsOf((c) => c === 0x5F || 'LNM'.includes(category[c][0]) || otherAlphabetic[c] === 1);

Bronze.fs.writeText('src/layout/text_case_data.inc', `${head}
// Characters lo, lo + step, ... hi and how far the other case is.
struct CaseRun {
    uint32_t lo, hi;
    int32_t by;
    uint8_t step;
};
constexpr CaseRun kUpper[] = {
${rows(caseRuns(upper), 5)}};
constexpr CaseRun kLower[] = {
${rows(caseRuns(lower), 5)}};

// Those whose title case is not their capital.
constexpr struct { uint32_t cp, title; } kTitle[] = {
${rows(titleRows, 8)}};

// Those whose capitals are several.
struct Several {
    uint32_t cp;
    uint32_t upper[3];
    uint32_t title[3];
};
constexpr Several kSeveral[] = {
${rows(severalRows, 3)}};

// Letters, numbers, marks and the low line.
constexpr struct { uint32_t lo, hi; } kWordRuns[] = {
${rows(wordRuns, 6)}};
`);

// --- A sample of the line breaking test --------------------------------------

// ASCII beside ASCII is left out, which the breaker treats as CSS browsers do
// and not as UAX #14.
const cases = [];
let seen = 0;
for (const l of read('LineBreakTest.txt')) {
    const text = l.split('#')[0].trim();
    if (!text) continue;
    const cps = text.split(/\s+/).filter((w) => /^[0-9A-F]+$/.test(w)).map((h) => parseInt(h, 16));
    if (cps.some((c, i) => i > 0 && c < 0x80 && cps[i - 1] < 0x80)) continue;
    if (cps.length > 4 || seen++ % 37 === 0) cases.push(`"${text.replace(/÷/g, '/').replace(/×/g, 'x').replace(/\s+/g, ' ')}"`);
}
Bronze.fs.writeText('tests/line_break_cases.inc', `${head}// "/": a line may break here, "x": it may not.\n${rows(cases, 3)}`);

console.log(`Unicode ${version}: ${classRuns.length} class runs, ${wideRuns.length} wide runs, ${severalRows.length} special capitals, ` +
    `${wordRuns.length} word runs, ${cases.length} line breaking cases`);
