#include "layout/hyphenate.h"
#include <algorithm>
#include <string>
#include <unordered_map>

namespace htmlayout::layout {

// data/hyph-en-us.tex without its comments: patterns and exceptions, one a line
// (made by CMakeLists.txt).
extern const std::string_view kEnglishPatterns;

namespace {

// Words the patterns divide wrongly, or too seldom.
constexpr std::string_view kMoreWords[] = {
    "dem-o-crat", "dem-o-crats", "ex-traor-di-nary", "ex-traor-di-nar-ily", "re-spect-able", "re-spect-ably",
};

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// Liang's method. A pattern is letters with a digit between some of them
// ("1tion", "4ab."), a dot being the word's start or end. Every pattern that
// occurs in a word lays its digits there, the largest one at a place counts,
// and the word divides where that is odd.
class Patterns {
public:
    explicit Patterns(std::string_view list) {
        store_.reserve(2 * list.size());  // (what is stored is viewed, so it never moves)
        for (size_t i = 0; i < list.size();) {
            const size_t end = std::min(list.find('\n', i), list.size());
            const std::string_view line = list.substr(i, end - i);
            i = end + 1;
            if (line.empty()) continue;
            if (std::none_of(line.begin(), line.end(), isDigit)) addWord(line);
            else addPattern(line);
        }
        for (std::string_view word : kMoreWords) addWord(word);
    }

    void divide(const std::string& word, std::vector<uint32_t>& points) const {
        if (const auto known = words_.find(word); known != words_.end()) {
            points = known->second;
            return;
        }
        const std::string dotted = "." + word + ".";
        const std::string_view all = dotted;
        std::string most(all.size() + 1, '0');
        for (size_t a = 0; a < all.size(); ++a) {
            for (size_t n = 1; n <= longest_ && a + n <= all.size(); ++n) {
                const auto found = patterns_.find(all.substr(a, n));
                if (found == patterns_.end()) continue;
                for (size_t k = 0; k <= n; ++k) most[a + k] = std::max(most[a + k], found->second[k]);
            }
        }
        for (size_t i = 1; i < word.size(); ++i)
            if ((most[i + 1] - '0') % 2 == 1) points.push_back(static_cast<uint32_t>(i));
    }

private:
    std::string_view keep(std::string_view s) {
        const size_t at = store_.size();
        store_ += s;
        return std::string_view(store_).substr(at);
    }

    void addPattern(std::string_view line) {
        std::string letters, digits(1, '0');
        for (char c : line) {
            if (isDigit(c)) {
                digits.back() = c;
            } else {
                letters += c;
                digits += '0';
            }
        }
        longest_ = std::max(longest_, letters.size());
        const std::string_view key = keep(letters);
        patterns_.emplace(key, keep(digits));
    }

    // A word written with its divisions.
    void addWord(std::string_view line) {
        std::string word;
        std::vector<uint32_t> at;
        for (char c : line) {
            if (c == '-') at.push_back(static_cast<uint32_t>(word.size()));
            else word += c;
        }
        words_.emplace(std::move(word), std::move(at));
    }

    std::string store_;
    std::unordered_map<std::string_view, std::string_view> patterns_;  // letters to the digits around them
    std::unordered_map<std::string, std::vector<uint32_t>> words_;
    size_t longest_ = 0;
};

} // namespace

void hyphenateEnglish(std::string_view word, std::vector<uint32_t>& points) {
    points.clear();
    if (word.size() < 4 || word.size() > 63) return;
    std::string w(word);
    for (char& c : w) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c < 'a' || c > 'z') return;
    }
    static const Patterns patterns(kEnglishPatterns);
    patterns.divide(w, points);
}

} // namespace htmlayout::layout
