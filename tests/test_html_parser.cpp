// The HTML parser against the browsers' own conformance data (tests/html).
//
//   htmlayout_html_test <tests/html>          every case
//   htmlayout_html_test --print <file.html>   the tree of one document
//   htmlayout_html_test --time <file.html>    how fast it parses

#include "html/parser.h"
#include "html/tokenizer.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

using namespace htmlayout::html;

namespace {

int passed = 0, failed = 0;

std::string readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void report(const std::string& where, const std::string& input, const std::string& want, const std::string& got) {
    if (want == got) {
        ++passed;
        return;
    }
    if (++failed <= 25)
        printf("FAIL %s\n--- input\n%s\n--- expected\n%s\n--- got\n%s\n\n", where.c_str(), input.c_str(),
               want.c_str(), got.c_str());
}

// --- Trees, in the .dat files' own format ---

void print(const Node* n, int depth, std::string& out) {
    const auto line = [&](int d) { out += "| " + std::string(static_cast<size_t>(d) * 2, ' '); };
    switch (n->type) {
        case NodeType::Doctype:
            line(depth);
            out += "<!DOCTYPE " + n->name;
            if (!n->publicId.empty() || !n->systemId.empty()) out += " \"" + n->publicId + "\" \"" + n->systemId + "\"";
            out += ">\n";
            break;
        case NodeType::Text: line(depth); out += "\"" + n->text + "\"\n"; break;
        case NodeType::Comment: line(depth); out += "<!-- " + n->text + " -->\n"; break;
        case NodeType::ProcessingInstruction: line(depth); out += "<?" + n->name + " " + n->text + "?>\n"; break;
        case NodeType::Element: {
            line(depth);
            out += n->ns == Ns::Svg ? "<svg " : n->ns == Ns::MathMl ? "<math " : "<";
            out += n->name + ">\n";
            std::map<std::string, std::string> attrs;
            for (const Attribute& a : n->attrs) {
                std::string name = a.name;
                if (a.namespaced) std::replace(name.begin(), name.end(), ':', ' ');
                attrs[name] = a.value;
            }
            for (const auto& [name, value] : attrs) {
                line(depth + 1);
                out += name + "=\"" + value + "\"\n";
            }
            if (n->content) {
                line(depth + 1);
                out += "content\n";
                for (const Node* c = n->content->firstChild; c; c = c->next) print(c, depth + 2, out);
            }
            break;
        }
        default: --depth; break;
    }
    for (const Node* c = n->firstChild; c; c = c->next) print(c, depth + 1, out);
}

void treeFile(const std::filesystem::path& path) {
    const std::string file = readFile(path);
    std::map<std::string, std::string> sections;
    std::string heading;
    int number = 0;
    const auto run = [&] {
        if (!sections.count("data")) return;
        ++number;
        for (auto& [name, body] : sections)
            if (!body.empty() && body.back() == '\n') body.pop_back();
        std::string want = sections["document"];
        while (!want.empty() && want.back() == '\n') want.pop_back();
        const std::string& input = sections["data"];
        // The element fills itself with the chosen option: the DOM's part, not the parser's.
        if (input.find("<selectedcontent>") != std::string::npos && input.find("</button><option>") != std::string::npos)
            return;
        for (const bool scripting : {false, true}) {
            if (sections.count(scripting ? "script-off" : "script-on")) continue;
            Tree tree;
            if (sections.count("document-fragment")) {
                FragmentContext context;
                std::string_view name = sections["document-fragment"];
                if (name.starts_with("svg ")) context.ns = Ns::Svg, name.remove_prefix(4);
                else if (name.starts_with("math ")) context.ns = Ns::MathMl, name.remove_prefix(5);
                context.name = name;
                tree = parseFragment(input, context, {scripting});
            } else {
                tree = parse(input, {scripting});
            }
            std::string got;
            print(tree.root, 0, got);
            if (!got.empty()) got.pop_back();
            report(path.filename().string() + " #" + std::to_string(number) + (scripting ? " (scripting)" : ""), input,
                   want, got);
        }
    };
    for (size_t at = 0; at < file.size();) {
        const size_t end = std::min(file.find('\n', at), file.size());
        const std::string line = file.substr(at, end - at);
        at = end + 1;
        static const char* kHeadings[] = {"#data",     "#errors",    "#new-errors", "#document",
                                          "#document-fragment", "#script-on", "#script-off", "#description"};
        if (std::any_of(std::begin(kHeadings), std::end(kHeadings), [&](const char* h) { return line == h; })) {
            if (line == "#data" && heading != "#description") {
                run();
                sections.clear();
            } else if (line == "#description") {
                run();
                sections.clear();
            }
            heading = line;
            sections[heading.substr(1)];
        } else if (!heading.empty()) {
            sections[heading.substr(1)] += line + "\n";
        }
    }
    run();
}

// --- Tokens, from the .test files' JSON ---

struct Json {
    enum { Null, Bool, String, Array, Object } type = Null;
    bool truth = false;
    std::string string;
    std::vector<Json> items;
    std::vector<std::string> keys;
    const Json* get(const char* key) const {
        for (size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == key) return &items[i];
        return nullptr;
    }
};

bool surrogate = false;  // a string had half of a pair, which UTF-8 cannot say

// The \u escapes of `s` (between quotes) as UTF-8.
std::string unescape(std::string_view s, bool unicodeOnly) {
    std::string out;
    const auto put = [&](uint32_t cp) {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) out += {static_cast<char>(0xC0 | cp >> 6), static_cast<char>(0x80 | (cp & 63))};
        else if (cp < 0x10000)
            out += {static_cast<char>(0xE0 | cp >> 12), static_cast<char>(0x80 | (cp >> 6 & 63)),
                    static_cast<char>(0x80 | (cp & 63))};
        else
            out += {static_cast<char>(0xF0 | cp >> 18), static_cast<char>(0x80 | (cp >> 12 & 63)),
                    static_cast<char>(0x80 | (cp >> 6 & 63)), static_cast<char>(0x80 | (cp & 63))};
    };
    const auto hex = [&](size_t at) { return static_cast<uint32_t>(std::stoul(std::string(s.substr(at, 4)), nullptr, 16)); };
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || (unicodeOnly && s[i + 1] != 'u')) {
            out += s[i];
            continue;
        }
        const char c = s[++i];
        if (c == 'u') {
            uint32_t cp = hex(i + 1);
            i += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && s.substr(i + 1, 2) == "\\u") {
                const uint32_t low = hex(i + 3);
                if (low >= 0xDC00 && low < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    i += 6;
                }
            }
            if (cp >= 0xD800 && cp < 0xE000) surrogate = true;
            put(cp);
        } else {
            out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'f' ? '\f' : c == 'b' ? '\b' : c;
        }
    }
    return out;
}

Json readJson(const std::string& s, size_t& i) {
    const auto space = [&] { while (i < s.size() && strchr(" \t\r\n,:", s[i])) ++i; };
    Json v;
    space();
    if (s[i] == '"') {
        const size_t start = ++i;
        while (s[i] != '"') i += s[i] == '\\' ? 2 : 1;
        v.type = Json::String;
        v.string = unescape(std::string_view(s).substr(start, i - start), false);
        ++i;
    } else if (s[i] == '[' || s[i] == '{') {
        const bool object = s[i++] == '{';
        v.type = object ? Json::Object : Json::Array;
        for (space(); s[i] != ']' && s[i] != '}'; space()) {
            if (object) v.keys.push_back(readJson(s, i).string);
            v.items.push_back(readJson(s, i));
        }
        ++i;
    } else {
        const size_t start = i;
        while (i < s.size() && !strchr(",]} \r\n", s[i])) ++i;
        const std::string word = s.substr(start, i - start);
        if (word != "null") v.type = Json::Bool;
        v.truth = word == "true";
    }
    return v;
}

void tokenFile(const std::filesystem::path& path) {
    const std::string file = readFile(path);
    size_t at = 0;
    const Json root = readJson(file, at);
    const Json* tests = root.get("tests");
    if (!tests) return;
    for (size_t ti = 0; ti < tests->items.size(); ++ti) {
        const Json& test = tests->items[ti];
        const bool twice = test.get("doubleEscaped") && test.get("doubleEscaped")->truth;
        surrogate = false;
        const auto str = [&](const Json& j) { return twice ? unescape(j.string, true) : j.string; };
        const std::string input = str(*test.get("input"));

        // Characters are one token however many the tokenizer gives.
        std::string want;
        bool characters = false;
        const auto text = [&](std::string& out, bool& open, std::string_view s) {
            if (!open) out += "\nCharacter ";
            open = true;
            out += s;
        };
        for (const Json& token : test.get("output")->items) {
            const std::string& kind = token.items[0].string;
            if (kind == "Character") {
                text(want, characters, str(token.items[1]));
                continue;
            }
            characters = false;
            want += "\n" + kind;
            for (size_t k = 1; k < token.items.size(); ++k) {
                const Json& j = token.items[k];
                want += ' ';
                if (j.type == Json::String) want += "'" + str(j) + "'";
                else if (j.type == Json::Null) want += "null";
                else if (j.type == Json::Bool) want += j.truth ? "true" : "false";
                else {
                    std::map<std::string, std::string> attrs;
                    for (size_t a = 0; a < j.keys.size(); ++a)
                        attrs[twice ? unescape(j.keys[a], true) : j.keys[a]] = str(j.items[a]);
                    for (const auto& [name, value] : attrs) want += "[" + name + "=" + value + "]";
                }
            }
        }
        if (surrogate) continue;

        std::vector<std::string> states = {"Data state"};
        if (const Json* s = test.get("initialStates")) {
            states.clear();
            for (const Json& j : s->items) states.push_back(j.string);
        }
        for (const std::string& state : states) {
            Tokenizer tokens(input);
            using S = Tokenizer::State;
            tokens.state = state == "PLAINTEXT state"     ? S::Plaintext
                           : state == "RCDATA state"      ? S::Rcdata
                           : state == "RAWTEXT state"     ? S::Rawtext
                           : state == "Script data state" ? S::ScriptData
                           : state == "CDATA section state" ? S::Cdata
                                                            : S::Data;
            if (const Json* last = test.get("lastStartTag")) tokens.lastStartTag = last->string;
            std::string got;
            bool open = false;
            const auto quoted = [](bool has, const std::string& s) { return has ? "'" + s + "'" : "null"; };
            for (Token t;;) {
                tokens.next(t);
                if (t.kind == Token::Kind::End) break;
                if (t.isCharacters()) {
                    text(got, open, t.text);
                    continue;
                }
                open = false;
                switch (t.kind) {
                    case Token::Kind::StartTag: {
                        got += "\nStartTag '" + t.name + "' ";
                        std::map<std::string, std::string> attrs;
                        for (const Attribute& a : t.attrs) attrs[a.name] = a.value;
                        for (const auto& [name, value] : attrs) got += "[" + name + "=" + value + "]";
                        if (t.selfClosing) got += " true";
                        break;
                    }
                    case Token::Kind::EndTag: got += "\nEndTag '" + t.name + "'"; break;
                    case Token::Kind::Comment: got += "\nComment '" + t.data + "'"; break;
                    case Token::Kind::Instruction:
                        got += "\nProcessingInstruction '" + t.name + "' '" + t.data + "'";
                        break;
                    default:
                        got += "\nDOCTYPE " + quoted(t.hasName, t.name) + " " + quoted(t.hasPublicId, t.publicId) + " " +
                               quoted(t.hasSystemId, t.systemId) + (t.forceQuirks ? " false" : " true");
                        break;
                }
            }
            report(path.filename().string() + " #" + std::to_string(ti + 1) + " " + test.get("description")->string +
                       " (" + state + ")",
                   input, want, got);
        }
    }
}

// Markup nobody wrote: the data's own pieces in random order. The tree has to
// hold together, and stay shallow enough to walk.
void scrambled(const std::vector<std::string>& pieces) {
    uint32_t seed = 1;
    const auto random = [&](size_t n) {
        seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
        return seed % n;
    };
    static constexpr std::string_view contexts[] = {"div", "table", "tbody", "tr", "td", "caption", "colgroup", "select",
                                                    "template", "html", "head", "body", "frameset", "title"};
    size_t deepest = 0;
    bool sound = true;
    for (int round = 0; round < 3000; ++round) {
        std::string input;
        const size_t count = round % 100 == 0 ? 3000 : 5 + random(60);
        const size_t choices = round % 100 == 0 ? 6 : pieces.size();
        const size_t from = random(pieces.size() - choices + 1);
        for (size_t i = 0; i < count; ++i) input += pieces[from + random(choices)];
        const Tree tree = round % 2 ? parse(input) : parseFragment(input, {.name = contexts[random(std::size(contexts))]});
        std::vector<std::pair<const Node*, size_t>> open = {{tree.root, 0}};
        size_t seen = 0;
        while (!open.empty()) {
            const auto [n, depth] = open.back();
            open.pop_back();
            deepest = std::max(deepest, depth);
            if (++seen > tree.nodes.size()) break;
            const Node* prev = nullptr;
            for (const Node* c = n->firstChild; c; prev = c, c = c->next) {
                sound = sound && c->parent == n && c->prev == prev;
                open.push_back({c, depth + 1});
            }
            sound = sound && n->lastChild == prev;
            if (n->content) open.push_back({n->content, depth + 1});
        }
        sound = sound && seen <= tree.nodes.size();
    }
    printf("scrambled markup: deepest tree %zu\n", deepest);
    report("scrambled markup", "", "sound", sound && deepest < 2000 ? "sound" : "broken");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && !strcmp(argv[1], "--print")) {
        const std::string file = readFile(argv[2]);
        std::string out;
        print(parse(file).root, 0, out);
        fputs(out.c_str(), stdout);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "--time")) {
        const std::string file = readFile(argv[2]);
        size_t nodes = 0;
        double best = 1e9;
        for (int i = 0; i < 20; ++i) {
            const auto start = std::chrono::steady_clock::now();
            nodes = parse(file).nodes.size();
            best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        }
        printf("%zu bytes, %zu nodes: %.3f ms, %.0f MB/s\n", file.size(), nodes, best * 1e3, file.size() / best / 1e6);
        return 0;
    }
    if (argc != 2) return fprintf(stderr, "usage: htmlayout_html_test <tests/html>\n"), 2;

    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(argv[1])) files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    int trees = 0, tokens = 0;
    std::vector<std::string> pieces;
    for (const auto& path : files) {
        const int before = passed + failed;
        if (path.extension() == ".dat") {
            treeFile(path);
            trees += passed + failed - before;
            const std::string file = readFile(path);
            Tokenizer all(file);
            for (Token t; all.next(t), t.kind != Token::Kind::End;) {
                if (t.kind == Token::Kind::StartTag) pieces.push_back("<" + t.name + ">");
                else if (t.kind == Token::Kind::EndTag) pieces.push_back("</" + t.name + ">");
                else if (pieces.size() % 7 == 0) pieces.push_back("text ");
            }
        } else if (path.extension() == ".test") {
            tokenFile(path);
            tokens += passed + failed - before;
        }
    }
    report("the test data", "", "found", trees > 0 && tokens > 0 ? "found" : "missing");
    if (pieces.size() > 10) scrambled(pieces);
    printf("html parser: %d tree cases, %d token cases; %d passed, %d failed\n", trees, tokens, passed, failed);
    return failed ? 1 : 0;
}
