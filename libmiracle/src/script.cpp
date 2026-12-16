// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/script.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <functional>
#include <random>
#include <regex>
#include <set>

#include "miracle/format.h"

namespace miracle::script {

namespace {

// --- small text helpers -------------------------------------------------------

char lowerChar(char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), lowerChar);
    return out;
}

std::string upper(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); });
    return out;
}

bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(),
                      [](char x, char y) { return lowerChar(x) == lowerChar(y); });
}

std::size_t ifind(std::string_view hay, std::string_view needle, std::size_t from = 0) {
    if (needle.empty()) {
        return from <= hay.size() ? from : std::string_view::npos;
    }
    for (std::size_t i = from; i + needle.size() <= hay.size(); ++i) {
        if (iequals(hay.substr(i, needle.size()), needle)) {
            return i;
        }
    }
    return std::string_view::npos;
}

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool isBlank(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

bool isWordChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

std::string trim(std::string_view text) {
    std::size_t a = 0;
    std::size_t b = text.size();
    while (a < b && isSpace(text[a])) {
        ++a;
    }
    while (b > a && isSpace(text[b - 1])) {
        --b;
    }
    return std::string(text.substr(a, b - a));
}

std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && text[i] == ' ') {
            ++i;
        }
        const std::size_t start = i;
        while (i < text.size() && text[i] != ' ') {
            ++i;
        }
        if (i > start) {
            out.emplace_back(text.substr(start, i - start));
        }
    }
    return out;
}

std::string join(const std::vector<std::string>& parts, std::size_t from, std::size_t to,
                 std::string_view sep = " ") {
    std::string out;
    for (std::size_t i = from; i < to && i < parts.size(); ++i) {
        if (i > from) {
            out += sep;
        }
        out += parts[i];
    }
    return out;
}

std::optional<double> number(std::string_view text) {
    const std::string t = trim(text);
    if (t.empty()) {
        return std::nullopt;
    }
    std::size_t i = 0;
    if (t[i] == '-' || t[i] == '+') {
        ++i;
    }
    bool digits = false;
    bool dot = false;
    for (; i < t.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(t[i])) != 0) {
            digits = true;
        } else if (t[i] == '.' && !dot) {
            dot = true;
        } else {
            return std::nullopt;
        }
    }
    if (!digits) {
        return std::nullopt;
    }
    return std::strtod(t.c_str(), nullptr);
}

long long integer(std::string_view text, long long fallback = 0) {
    const auto n = number(text);
    return n ? static_cast<long long>(*n) : fallback;
}

bool truthy(std::string_view value) {
    return !value.empty() && value != "0" && !iequals(value, "$false");
}

const char* boolText(bool value) {
    return value ? "$true" : "$false";
}

// --- tokens: mIRC's $gettok and friends ----------------------------------------

std::vector<std::string> tokens(std::string_view text, char sep) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == sep) {
            if (i > start) {  // empty tokens do not count, as in mIRC
                out.emplace_back(text.substr(start, i - start));
            }
            start = i + 1;
        }
    }
    return out;
}

std::string joinTokens(const std::vector<std::string>& toks, char sep) {
    std::string out;
    for (std::size_t i = 0; i < toks.size(); ++i) {
        if (i > 0) {
            out += sep;
        }
        out += toks[i];
    }
    return out;
}

/// "N", "N-" or "N-M", negative counting from the end, to a 0-based
/// half-open range clamped to `count`. Nothing for 0 or out of range.
std::optional<std::pair<std::size_t, std::size_t>> tokenRange(std::string_view spec,
                                                               std::size_t count) {
    const std::string s = trim(spec);
    const auto resolve = [count](long long n) -> long long {
        return n < 0 ? static_cast<long long>(count) + n + 1 : n;
    };
    std::size_t dash = s.find('-', 1);
    long long first = 0;
    long long last = 0;
    if (dash == std::string::npos) {
        first = last = resolve(integer(s));
    } else {
        first = resolve(integer(s.substr(0, dash)));
        const std::string tail = s.substr(dash + 1);
        last = tail.empty() ? static_cast<long long>(count) : resolve(integer(tail));
    }
    if (first < 1 || first > static_cast<long long>(count) || last < first) {
        return std::nullopt;
    }
    last = std::min<long long>(last, static_cast<long long>(count));
    return std::make_pair(static_cast<std::size_t>(first - 1), static_cast<std::size_t>(last));
}

char tokenChar(std::string_view code) {
    return static_cast<char>(integer(code, 32));
}

// --- time ----------------------------------------------------------------------

std::tm localTime(std::time_t t) {
    std::tm out{};
#if defined(_WIN32)
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

/// mIRC's $asctime formats: yyyy yy mmmm mmm mm m dddd ddd dd d HH H hh h nn
/// n ss s TT tt.
std::string formatTime(std::time_t when, std::string_view format) {
    static const char* const months[] = {"January", "February", "March",     "April",
                                         "May",     "June",     "July",      "August",
                                         "September", "October", "November", "December"};
    static const char* const days[] = {"Sunday",   "Monday", "Tuesday", "Wednesday",
                                       "Thursday", "Friday", "Saturday"};
    const std::tm tm = localTime(when);
    const auto two = [](int v) {
        char buf[16];  // room for any int, not just the two digits a date field has
        std::snprintf(buf, sizeof buf, "%02d", v);
        return std::string(buf);
    };
    std::string out;
    std::size_t i = 0;
    const auto run = [&](char c) {
        std::size_t n = 0;
        while (i + n < format.size() && format[i + n] == c) {
            ++n;
        }
        return n;
    };
    while (i < format.size()) {
        const char c = format[i];
        const std::size_t n = run(c);
        const int hour12 = tm.tm_hour % 12 == 0 ? 12 : tm.tm_hour % 12;
        if (c == 'y' && n >= 4) {
            out += std::to_string(tm.tm_year + 1900);
            i += 4;
        } else if (c == 'y' && n >= 2) {
            out += two((tm.tm_year + 1900) % 100);
            i += 2;
        } else if (c == 'm') {
            if (n >= 4) {
                out += months[tm.tm_mon];
                i += 4;
            } else if (n == 3) {
                out += std::string(months[tm.tm_mon]).substr(0, 3);
                i += 3;
            } else if (n == 2) {
                out += two(tm.tm_mon + 1);
                i += 2;
            } else {
                out += std::to_string(tm.tm_mon + 1);
                i += 1;
            }
        } else if (c == 'd') {
            if (n >= 4) {
                out += days[tm.tm_wday];
                i += 4;
            } else if (n == 3) {
                out += std::string(days[tm.tm_wday]).substr(0, 3);
                i += 3;
            } else if (n == 2) {
                out += two(tm.tm_mday);
                i += 2;
            } else {
                out += std::to_string(tm.tm_mday);
                i += 1;
            }
        } else if (c == 'H' || c == 'h' || c == 'n' || c == 's') {
            const int v = c == 'H' ? tm.tm_hour : c == 'h' ? hour12 : c == 'n' ? tm.tm_min : tm.tm_sec;
            if (n >= 2) {
                out += two(v);
                i += 2;
            } else {
                out += std::to_string(v);
                i += 1;
            }
        } else if ((c == 'T' || c == 't') && n >= 2) {
            const char* am = tm.tm_hour < 12 ? "am" : "pm";
            out += c == 'T' ? upper(am) : std::string(am);
            i += 2;
        } else {
            out += c;
            ++i;
        }
    }
    return out;
}

std::string duration(long long seconds) {
    struct Unit {
        long long size;
        const char* one;
        const char* many;
    };
    static const Unit units[] = {{604800, "wk", "wks"},   {86400, "day", "days"},
                                 {3600, "hr", "hrs"},     {60, "min", "mins"},
                                 {1, "sec", "secs"}};
    if (seconds <= 0) {
        return "0secs";
    }
    std::string out;
    for (const Unit& unit : units) {
        const long long n = seconds / unit.size;
        seconds %= unit.size;
        if (n > 0) {
            if (!out.empty()) {
                out += ' ';
            }
            out += std::to_string(n) + (n == 1 ? unit.one : unit.many);
        }
    }
    return out;
}

// --- the statement tree -----------------------------------------------------------

struct Stmt;
using Block = std::vector<Stmt>;

struct Stmt {
    enum class Kind { Command, If, While, Group };
    Kind kind = Kind::Command;
    int line = 0;
    std::string text;  ///< Command: as written. While: the condition.
    /// If: each condition with its body; an empty condition is the else.
    std::vector<std::pair<std::string, Block>> branches;
    Block body;  ///< While and Group.
};

struct ScriptError {
    std::string message;
};

// --- parsing --------------------------------------------------------------------

/// Turns script text into statements. Commands are separated by line breaks
/// and by a "|" standing alone; "{" and "}" group when they stand alone too,
/// which is mIRC's rule and what lets a "}" inside a word stay a character.
class Parser {
public:
    Parser(std::string_view source, int firstLine, std::vector<std::string>& errors,
           std::string scriptName)
        : src_(source), line_(firstLine), errors_(errors), name_(std::move(scriptName)) {}

    enum class Until { End, Brace, LineEnd };

    Block parseBlock(Until until) {
        Block block;
        while (true) {
            skipSeparators(until == Until::LineEnd);
            if (atEnd()) {
                if (until == Until::Brace) {
                    error("a { has no matching }");
                }
                return block;
            }
            if (until == Until::LineEnd && src_[pos_] == '\n') {
                return block;
            }
            if (standalone('}')) {
                if (until == Until::Brace) {
                    ++pos_;
                    return block;
                }
                error("a } with no { before it");
                ++pos_;
                continue;
            }
            block.push_back(parseStatement(until));
        }
    }

    [[nodiscard]] std::size_t position() const { return pos_; }
    [[nodiscard]] int line() const { return line_; }
    /// Moves to `pos`, keeping the line count right.
    void setPosition(std::size_t pos) {
        pos = std::min(pos, src_.size());
        if (pos > pos_) {
            line_ += static_cast<int>(std::count(src_.begin() + static_cast<long>(pos_),
                                                 src_.begin() + static_cast<long>(pos), '\n'));
        } else {
            line_ -= static_cast<int>(std::count(src_.begin() + static_cast<long>(pos),
                                                 src_.begin() + static_cast<long>(pos_), '\n'));
        }
        pos_ = pos;
    }

    bool atEnd() const { return pos_ >= src_.size(); }

    void error(const std::string& what) {
        errors_.push_back(name_ + ":" + std::to_string(line_) + ": " + what);
    }

    /// The character at pos_ is `c` with whitespace (or nothing) either side.
    [[nodiscard]] bool standalone(char c) const {
        if (atEnd() || src_[pos_] != c) {
            return false;
        }
        const bool before = pos_ == 0 || isSpace(src_[pos_ - 1]);
        const bool after = pos_ + 1 >= src_.size() || isSpace(src_[pos_ + 1]);
        return before && after;
    }

    /// A "{" that opens a body right after a header: "…:#:{" has no space
    /// before it, which only the header allows.
    [[nodiscard]] bool opensBody() const {
        return !atEnd() && src_[pos_] == '{' &&
               (pos_ + 1 >= src_.size() || isSpace(src_[pos_ + 1]));
    }

    void skipBlanks() {
        while (!atEnd() && isBlank(src_[pos_])) {
            ++pos_;
        }
    }

    void skipSpaces() {
        while (!atEnd() && isSpace(src_[pos_])) {
            if (src_[pos_] == '\n') {
                ++line_;
            }
            ++pos_;
        }
    }

    std::string peekWord() const {
        std::size_t end = pos_;
        while (end < src_.size() && !isSpace(src_[end])) {
            ++end;
        }
        return std::string(src_.substr(pos_, end - pos_));
    }

private:
    void skipSeparators(bool stopAtNewline) {
        while (!atEnd()) {
            const char c = src_[pos_];
            if (c == '\n') {
                if (stopAtNewline) {
                    return;
                }
                ++line_;
                ++pos_;
            } else if (isBlank(c)) {
                ++pos_;
            } else if (standalone('|')) {
                ++pos_;
            } else if (c == ';' && (pos_ == 0 || src_[pos_ - 1] == '\n' || isBlank(src_[pos_ - 1]))) {
                // A comment runs to the end of the line, when ; starts a
                // statement. Inside a command it is an ordinary character.
                while (!atEnd() && src_[pos_] != '\n') {
                    ++pos_;
                }
            } else {
                return;
            }
        }
    }

    Stmt parseStatement(Until until) {
        if (standalone('{')) {
            Stmt group;
            group.kind = Stmt::Kind::Group;
            group.line = line_;
            ++pos_;
            group.body = parseBlock(Until::Brace);
            return group;
        }
        const std::string word = lower(peekWord());
        if (word == "if" || word.rfind("if(", 0) == 0) {
            return parseIf(until);
        }
        if (word == "while" || word.rfind("while(", 0) == 0) {
            return parseWhile(until);
        }
        if (word == "else" || word == "elseif") {
            error("an " + word + " with no if before it");
        }
        return parseCommand(until);
    }

    /// A command runs to the end of the line, to a lone "|", or to a lone
    /// "}" that closes the block it is in.
    Stmt parseCommand(Until until) {
        Stmt stmt;
        stmt.line = line_;
        const std::size_t start = pos_;
        while (!atEnd() && src_[pos_] != '\n') {
            if (standalone('|')) {
                break;
            }
            if (until == Until::Brace && standalone('}')) {
                break;
            }
            ++pos_;
        }
        stmt.text = trim(src_.substr(start, pos_ - start));
        return stmt;
    }

    /// The text inside the parentheses after if/elseif/while.
    std::optional<std::string> parseCondition() {
        skipBlanks();
        if (atEnd() || src_[pos_] != '(') {
            error("a condition must be in parentheses: if (%x == 1) { … }");
            return std::nullopt;
        }
        int depth = 0;
        const std::size_t start = pos_;
        for (; pos_ < src_.size(); ++pos_) {
            const char c = src_[pos_];
            if (c == '\n') {
                break;
            }
            if (c == '(') {
                ++depth;
            } else if (c == ')') {
                --depth;
                if (depth == 0) {
                    ++pos_;
                    return std::string(src_.substr(start + 1, pos_ - start - 2));
                }
            }
        }
        error("a condition's ( has no matching )");
        return std::nullopt;
    }

    /// What follows a condition: a { block } or one command on that line.
    Block parseBody(Until until) {
        const std::size_t save = pos_;
        const int saveLine = line_;
        skipSpaces();
        if (opensBody()) {  // "if (x) {" and "if (x){" alike
            ++pos_;
            return parseBlock(Until::Brace);
        }
        pos_ = save;
        line_ = saveLine;
        skipBlanks();
        Block single;
        if (!atEnd() && src_[pos_] != '\n' && !standalone('|') &&
            !(until == Until::Brace && standalone('}'))) {
            single.push_back(parseStatement(until));
        }
        return single;
    }

    Stmt parseIf(Until until) {
        Stmt stmt;
        stmt.kind = Stmt::Kind::If;
        stmt.line = line_;
        pos_ += 2;  // "if"
        auto cond = parseCondition();
        stmt.branches.emplace_back(cond.value_or("0"), parseBody(until));
        // elseif / else may follow on the same line or on the next ones.
        while (true) {
            const std::size_t save = pos_;
            const int saveLine = line_;
            skipSpaces();
            while (standalone('|')) {
                ++pos_;
                skipSpaces();
            }
            const std::string word = lower(peekWord());
            if (word == "elseif" || word.rfind("elseif(", 0) == 0) {
                pos_ += 6;
                auto c = parseCondition();
                stmt.branches.emplace_back(c.value_or("0"), parseBody(until));
            } else if (word == "else") {
                pos_ += 4;
                skipBlanks();
                const std::string next = lower(peekWord());
                if (next == "if" || next.rfind("if(", 0) == 0) {
                    pos_ += 2;
                    auto c = parseCondition();
                    stmt.branches.emplace_back(c.value_or("0"), parseBody(until));
                    continue;
                }
                stmt.branches.emplace_back(std::string(), parseBody(until));
                return stmt;
            } else {
                pos_ = save;
                line_ = saveLine;
                return stmt;
            }
        }
    }

    Stmt parseWhile(Until until) {
        Stmt stmt;
        stmt.kind = Stmt::Kind::While;
        stmt.line = line_;
        pos_ += 5;  // "while"
        stmt.text = parseCondition().value_or("0");
        stmt.body = parseBody(until);
        return stmt;
    }

    std::string_view src_;
    std::size_t pos_ = 0;
    int line_ = 1;
    std::vector<std::string>& errors_;
    std::string name_;
};

// --- conditions -------------------------------------------------------------------

struct CondToken {
    enum class Kind { Open, Close, And, Or, Not, Word };
    Kind kind;
    std::string text;
};

/// Splits a condition into words, the operators && || and !, and the
/// parentheses that group — as opposed to those of an identifier's call,
/// which belong to their word: "($len(%x) > 3)" is a group around three
/// words.
std::vector<CondToken> tokenizeCondition(std::string_view text) {
    std::vector<CondToken> out;
    std::size_t i = 0;
    const auto flushWord = [&](std::string& word) {
        if (word.empty()) {
            return;
        }
        if (word == "&&") {
            out.push_back({CondToken::Kind::And, {}});
        } else if (word == "||") {
            out.push_back({CondToken::Kind::Or, {}});
        } else {
            out.push_back({CondToken::Kind::Word, word});
        }
        word.clear();
    };
    std::string word;
    int depth = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (depth == 0 && c == ' ') {
            flushWord(word);
            ++i;
            continue;
        }
        if (word.empty() && depth == 0) {
            if (c == '(') {
                out.push_back({CondToken::Kind::Open, {}});
                ++i;
                continue;
            }
            // "!" negates what follows unless it starts an operator: != !==
            // or a negated word operator such as !isin, which the
            // comparison handles.
            if (c == '!' && i + 1 < text.size() && text[i + 1] != '=' &&
                !std::isalpha(static_cast<unsigned char>(text[i + 1]))) {
                out.push_back({CondToken::Kind::Not, {}});
                ++i;
                continue;
            }
        }
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            if (depth == 0) {
                flushWord(word);
                out.push_back({CondToken::Kind::Close, {}});
                ++i;
                continue;
            }
            --depth;
        }
        word += c;
        ++i;
    }
    flushWord(word);
    return out;
}

const std::set<std::string>& comparisonOperators() {
    static const std::set<std::string> ops = {
        "==",     "!=",      "===",     "!==",     "<",       ">",       "<=",
        ">=",     "//",      "\\\\",    "isin",    "isincs",  "iswm",    "iswmcs",
        "isnum",  "isletter", "isalnum", "isalpha", "islower", "isupper", "ison",
        "isop",   "ishop",   "isvoice", "isreg",   "ischan"};
    return ops;
}

/// "isin", "!isin", "==" and so on; empty if `word` is not an operator.
std::pair<std::string, bool> asOperator(const std::string& word) {
    const std::string w = lower(word);
    if (comparisonOperators().count(w) > 0) {
        return {w, false};
    }
    if (w.size() > 1 && w[0] == '!' && std::isalpha(static_cast<unsigned char>(w[1])) &&
        comparisonOperators().count(w.substr(1)) > 0) {
        return {w.substr(1), true};
    }
    return {{}, false};
}

}  // namespace

// --- wildcard match, arithmetic ---------------------------------------------------------

namespace {

bool wildcard(std::string_view pattern, std::string_view text, bool caseSensitive) {
    const auto same = [caseSensitive](char a, char b) {
        return caseSensitive ? a == b : lowerChar(a) == lowerChar(b);
    };
    std::size_t p = 0;
    std::size_t t = 0;
    std::size_t star = std::string_view::npos;
    std::size_t mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || same(pattern[p], text[t]))) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') {
        ++p;
    }
    return p == pattern.size();
}

}  // namespace

bool wildcardMatch(std::string_view pattern, std::string_view text) {
    return wildcard(pattern, text, false);
}

namespace {

class Calculator {
public:
    explicit Calculator(std::string_view text) : s_(text) {}

    std::optional<double> run() {
        const auto v = sum();
        skip();
        if (!v || pos_ != s_.size()) {
            return std::nullopt;
        }
        return v;
    }

private:
    void skip() {
        while (pos_ < s_.size() && isSpace(s_[pos_])) {
            ++pos_;
        }
    }

    bool eat(char c) {
        skip();
        if (pos_ < s_.size() && s_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    std::optional<double> sum() {
        auto left = product();
        while (left) {
            if (eat('+')) {
                const auto r = product();
                if (!r) {
                    return std::nullopt;
                }
                *left += *r;
            } else if (eat('-')) {
                const auto r = product();
                if (!r) {
                    return std::nullopt;
                }
                *left -= *r;
            } else {
                break;
            }
        }
        return left;
    }

    std::optional<double> product() {
        auto left = power();
        while (left) {
            skip();
            if (s_.substr(pos_, 2) == "//") {
                pos_ += 2;
                const auto r = power();
                if (!r) {
                    return std::nullopt;
                }
                *left = *r == 0 ? 0 : std::floor(*left / *r);
            } else if (eat('*')) {
                const auto r = power();
                if (!r) {
                    return std::nullopt;
                }
                *left *= *r;
            } else if (eat('/')) {
                const auto r = power();
                if (!r) {
                    return std::nullopt;
                }
                *left = *r == 0 ? 0 : *left / *r;  // mIRC: division by zero is 0
            } else if (eat('%')) {
                const auto r = power();
                if (!r) {
                    return std::nullopt;
                }
                *left = *r == 0 ? 0 : std::fmod(*left, *r);
            } else {
                break;
            }
        }
        return left;
    }

    std::optional<double> power() {
        auto base = unary();
        if (base && eat('^')) {
            const auto exponent = power();
            if (!exponent) {
                return std::nullopt;
            }
            return std::pow(*base, *exponent);
        }
        return base;
    }

    std::optional<double> unary() {
        if (eat('-')) {
            const auto v = unary();
            return v ? std::optional<double>(-*v) : std::nullopt;
        }
        if (eat('+')) {
            return unary();
        }
        return atom();
    }

    std::optional<double> atom() {
        if (eat('(')) {
            const auto v = sum();
            if (!v || !eat(')')) {
                return std::nullopt;
            }
            return v;
        }
        skip();
        const std::size_t start = pos_;
        while (pos_ < s_.size() &&
               (std::isdigit(static_cast<unsigned char>(s_[pos_])) != 0 || s_[pos_] == '.')) {
            ++pos_;
        }
        if (pos_ == start) {
            return std::nullopt;
        }
        return number(s_.substr(start, pos_ - start));
    }

    std::string_view s_;
    std::size_t pos_ = 0;
};

}  // namespace

std::optional<double> calculate(std::string_view expression) {
    if (trim(expression).empty()) {
        return 0.0;
    }
    return Calculator(expression).run();
}

std::string formatNumber(double value) {
    if (!std::isfinite(value)) {
        return "0";
    }
    if (std::fabs(value - std::round(value)) < 1e-9 && std::fabs(value) < 1e15) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(std::llround(value)));
        return buf;
    }
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", value);
    std::string out = buf;
    while (!out.empty() && out.back() == '0') {
        out.pop_back();
    }
    if (!out.empty() && out.back() == '.') {
        out.pop_back();
    }
    return out;
}

// --- the engine -------------------------------------------------------------------

namespace {

struct Alias {
    std::string name;  ///< Lower case.
    std::string script;
    Block body;
    bool local = false;  ///< alias -l: callable only from its own script.
};

enum class Where { Any, Channel, Private, Channels };

struct Handler {
    std::string event;  ///< Upper case.
    std::string script;
    int line = 0;
    std::string match;     ///< TEXT/ACTION/NOTICE/RAW: the wildcard text.
    bool regex = false;    ///< match is /regex/flags.
    bool regexIcase = false;
    std::string numeric;   ///< RAW: the numeric, or *.
    Where where = Where::Any;
    std::vector<std::string> channels;  ///< Where::Channels.
    std::string matchSpec;  ///< As written, for /scripts.
    std::string whereSpec;
    Block body;
};

struct Script {
    std::string name;
    std::vector<Alias> aliases;
    std::vector<Handler> handlers;
};

/// How a run of statements ended.
enum class Flow { Normal, Return, Halt, Break, Continue };

struct Frame {
    Context context;
    std::vector<std::string> args;
    std::map<std::string, std::string> locals;
    bool isid = false;       ///< Called as $alias(…), so /return gives a value.
    bool literal = false;    ///< Typed with a single "/": nothing is evaluated.
    std::string returned;
    std::string script;      ///< For error messages and alias -l.
    int depth = 0;
};

struct Timer {
    std::string name;
    long long repetitions = 1;  ///< 0: forever.
    std::chrono::milliseconds interval{1000};
    std::chrono::steady_clock::time_point due;
    Block body;
    Frame frame;  ///< As it was when the timer was set.
};

/// Events and how many colon-separated fields follow the level and event
/// name before the commands.
struct EventShape {
    bool match = false;
    bool where = false;
};

std::optional<EventShape> eventShape(const std::string& event) {
    static const std::map<std::string, EventShape> shapes = {
        {"TEXT", {true, true}},    {"ACTION", {true, true}},   {"NOTICE", {true, true}},
        {"JOIN", {false, true}},   {"PART", {false, true}},    {"KICK", {false, true}},
        {"TOPIC", {false, true}},  {"INPUT", {false, true}},   {"OP", {false, true}},
        {"DEOP", {false, true}},   {"VOICE", {false, true}},   {"DEVOICE", {false, true}},
        {"MODE", {false, true}},   {"QUIT", {false, false}},   {"NICK", {false, false}},
        {"CONNECT", {false, false}}, {"DISCONNECT", {false, false}}, {"START", {false, false}},
        {"LOAD", {false, false}},  {"UNLOAD", {false, false}}, {"EXIT", {false, false}},
    };
    const auto it = shapes.find(event);
    if (it == shapes.end()) {
        return std::nullopt;
    }
    return it->second;
}

}  // namespace

struct Engine::Impl {
    explicit Impl(Host& h) : host(h), rng(std::random_device{}()) {}

    Host& host;
    std::vector<std::shared_ptr<const Script>> scripts;
    std::map<std::string, std::string> globals;
    std::vector<Timer> timers;
    std::size_t stepLimit = 1'000'000;
    std::size_t steps = 0;
    int runDepth = 0;
    bool haltdef = false;
    std::string currentScript;
    int currentLine = 0;
    std::mt19937 rng;
    std::vector<std::string> regml;  ///< What the last $regex captured.

    static constexpr int kMaxDepth = 100;
    static constexpr std::size_t kMaxRegexInput = 4096;
    static constexpr std::size_t kMaxText = 1 << 20;  ///< Longest value a script can build.

    // --- lookup ---------------------------------------------------------------

    /// The alias, with the script that holds it kept alive for as long as
    /// the caller holds the pair: an alias may /unload its own script.
    using FoundAlias = std::pair<std::shared_ptr<const Script>, const Alias*>;

    FoundAlias findAlias(std::string_view name, std::string_view fromScript) const {
        const std::string want = lower(name);
        for (const auto& script : scripts) {
            for (const Alias& alias : script->aliases) {
                if (alias.name == want && (!alias.local || alias.script == fromScript)) {
                    return {script, &alias};
                }
            }
        }
        return {nullptr, nullptr};
    }

    static bool isInternal(const std::string& name) {
        static const std::set<std::string> internal = {
            "var",  "set",    "unset", "inc",      "dec",  "echo",     "return", "halt",
            "haltdef", "break", "continue", "timers", "noop", "tokenize", "unsetall"};
        return internal.count(name) > 0 ||
               (name.rfind("timer", 0) == 0 && name.size() > 5) || name == "timer";
    }

    // --- running ----------------------------------------------------------------

    /// Runs `body` as the outermost thing happening: counts steps from zero,
    /// and turns a ScriptError into a report through the host.
    Flow runTop(const Block& body, Frame& frame) {
        const bool outer = runDepth == 0;
        if (outer) {
            steps = 0;
        }
        ++runDepth;
        Flow flow = Flow::Normal;
        try {
            flow = run(body, frame);
        } catch (const HaltSignal&) {
            haltdef = true;
            flow = Flow::Halt;
        } catch (const ScriptError& e) {
            std::string where = currentScript.empty() ? std::string("script") : currentScript;
            host.error(where + ":" + std::to_string(currentLine) + ": " + e.message, frame.context);
            flow = Flow::Halt;
        }
        --runDepth;
        return flow;
    }

    Flow run(const Block& block, Frame& frame) {
        for (const Stmt& stmt : block) {
            if (++steps > stepLimit) {
                throw ScriptError{"stopped after " + std::to_string(stepLimit) +
                                  " steps: is there a loop that never ends?"};
            }
            currentScript = frame.script;
            currentLine = stmt.line;
            Flow flow = Flow::Normal;
            switch (stmt.kind) {
            case Stmt::Kind::Command:
                flow = command(stmt.text, frame);
                break;
            case Stmt::Kind::Group:
                flow = run(stmt.body, frame);
                break;
            case Stmt::Kind::If:
                for (const auto& [cond, body] : stmt.branches) {
                    currentLine = stmt.line;
                    if (cond.empty() || condition(cond, frame)) {
                        flow = run(body, frame);
                        break;
                    }
                }
                break;
            case Stmt::Kind::While:
                while (true) {
                    currentLine = stmt.line;
                    if (++steps > stepLimit) {
                        throw ScriptError{"stopped after " + std::to_string(stepLimit) +
                                          " steps: is there a loop that never ends?"};
                    }
                    if (!condition(stmt.text, frame)) {
                        break;
                    }
                    flow = run(stmt.body, frame);
                    if (flow == Flow::Break) {
                        flow = Flow::Normal;
                        break;
                    }
                    if (flow == Flow::Continue) {
                        flow = Flow::Normal;
                        continue;
                    }
                    if (flow != Flow::Normal) {
                        break;
                    }
                }
                break;
            }
            if (flow != Flow::Normal) {
                return flow;
            }
        }
        return Flow::Normal;
    }

    std::string eval(std::string_view text, Frame& frame) {
        if (frame.literal) {
            return std::string(text);
        }
        return evaluateText(text, frame);
    }

    /// One command, as written. The command's name comes from the script,
    /// never from what evaluating it produced.
    Flow command(const std::string& text, Frame& frame) {
        std::size_t i = 0;
        while (i < text.size() && (text[i] == '/' || text[i] == '.')) {
            ++i;  // "/msg" and ".msg" (quietly) are both just msg
        }
        bool forceBuiltin = false;
        if (i < text.size() && text[i] == '!') {
            forceBuiltin = true;
            ++i;
        }
        std::size_t end = i;
        while (end < text.size() && !isSpace(text[end])) {
            ++end;
        }
        const std::string name = lower(std::string_view(text).substr(i, end - i));
        while (end < text.size() && isSpace(text[end])) {
            ++end;
        }
        const std::string_view rest = std::string_view(text).substr(end);
        if (name.empty()) {
            return Flow::Normal;
        }
        return dispatch(name, rest, frame, forceBuiltin);
    }

    Flow dispatch(const std::string& name, std::string_view rest, Frame& frame, bool forceBuiltin) {
        if (name == "halt") {
            haltdef = true;
            return Flow::Halt;
        }
        if (name == "haltdef") {
            haltdef = true;
            return Flow::Normal;
        }
        if (name == "return") {
            frame.returned = eval(rest, frame);
            return Flow::Return;
        }
        if (name == "break") {
            return Flow::Break;
        }
        if (name == "continue") {
            return Flow::Continue;
        }
        if (name == "var") {
            cmdVar(rest, frame);
            return Flow::Normal;
        }
        if (name == "set") {
            cmdSet(rest, frame);
            return Flow::Normal;
        }
        if (name == "unset") {
            cmdUnset(rest, frame);
            return Flow::Normal;
        }
        if (name == "unsetall") {
            globals.clear();
            host.globalsChanged();
            return Flow::Normal;
        }
        if (name == "inc" || name == "dec") {
            cmdIncDec(rest, frame, name == "inc" ? 1 : -1);
            return Flow::Normal;
        }
        if (name == "echo") {
            cmdEcho(eval(rest, frame), frame);
            return Flow::Normal;
        }
        if (name == "noop") {
            (void)eval(rest, frame);
            return Flow::Normal;
        }
        if (name == "tokenize") {
            const auto w = words(rest);
            if (w.empty()) {
                throw ScriptError{"/tokenize <character code> <text>"};
            }
            const char sep = tokenChar(eval(w[0], frame));
            const std::size_t at = rest.find(w[0]) + w[0].size();
            frame.args = tokens(eval(trim(rest.substr(at)), frame), sep);
            return Flow::Normal;
        }
        if (name == "timers") {
            cmdTimers(rest, frame);
            return Flow::Normal;
        }
        if (name.rfind("timer", 0) == 0) {
            cmdTimer(name.substr(5), rest, frame);
            return Flow::Normal;
        }

        const std::string args = eval(rest, frame);
        if (host.command(name, args, frame.context)) {
            return Flow::Normal;
        }
        if (!forceBuiltin) {
            if (const FoundAlias found = findAlias(name, frame.script); found.second != nullptr) {
                callAlias(*found.second, words(args), frame.context, false, frame.depth);
                return Flow::Normal;
            }
        }
        throw ScriptError{"/" + name + ": no such command"};
    }

    /// Runs an alias. Returns what it /return'ed.
    std::string callAlias(const Alias& alias, std::vector<std::string> args, const Context& context,
                          bool isid, int depth) {
        if (depth >= kMaxDepth) {
            throw ScriptError{"/" + alias.name + ": aliases nested more than " +
                              std::to_string(kMaxDepth) + " deep"};
        }
        Frame frame;
        frame.context = context;
        frame.args = std::move(args);
        frame.isid = isid;
        frame.script = alias.script;
        frame.depth = depth + 1;
        const std::string savedScript = currentScript;
        const int savedLine = currentLine;
        const Flow flow = run(alias.body, frame);
        currentScript = savedScript;
        currentLine = savedLine;
        if (flow == Flow::Halt) {
            // /halt stops everything, the caller included.
            throw HaltSignal{};
        }
        return frame.returned;
    }

    /// /halt inside an alias stops the alias's caller too. Carried as an
    /// exception to the outermost run, where it becomes Flow::Halt.
    struct HaltSignal {};

    // --- variables ----------------------------------------------------------------

    static std::string varName(std::string_view token) {
        std::string_view t = token;
        if (!t.empty() && t[0] == '%') {
            t.remove_prefix(1);
        }
        return lower(t);
    }

    void cmdVar(std::string_view rest, Frame& frame) {
        // var [-g] %a = 1, %b = 2   — or without the "="
        std::string text = trim(rest);
        bool global = false;
        while (text.size() > 1 && text[0] == '-') {
            const std::size_t sp = text.find(' ');
            const std::string sw = text.substr(1, sp == std::string::npos ? std::string::npos : sp - 1);
            global = global || sw.find('g') != std::string::npos;
            text = sp == std::string::npos ? std::string() : trim(text.substr(sp + 1));
        }
        // Split on ", %" at the top level, so commas inside $identifiers stay.
        std::vector<std::string> decls;
        int depth = 0;
        std::size_t start = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '(') {
                ++depth;
            } else if (text[i] == ')') {
                depth = std::max(0, depth - 1);
            } else if (text[i] == ',' && depth == 0) {
                std::size_t j = i + 1;
                while (j < text.size() && text[j] == ' ') {
                    ++j;
                }
                if (j < text.size() && text[j] == '%') {
                    decls.push_back(text.substr(start, i - start));
                    start = j;
                    i = j - 1;
                }
            }
        }
        decls.push_back(text.substr(start));
        for (const std::string& decl : decls) {
            std::string d = trim(decl);
            if (d.empty() || d[0] != '%') {
                throw ScriptError{"/var: a variable starts with %"};
            }
            std::size_t sp = d.find(' ');
            const std::string name = varName(d.substr(0, sp));
            std::string value = sp == std::string::npos ? std::string() : trim(d.substr(sp + 1));
            if (!value.empty() && value[0] == '=' && (value.size() == 1 || value[1] == ' ')) {
                value = trim(value.substr(1));
            }
            const std::string evaluated = eval(value, frame);
            if (global) {
                globals[name] = evaluated;
                host.globalsChanged();
            } else {
                frame.locals[name] = evaluated;
            }
        }
    }

    /// The name and the raw value of "/set [-switches] %name value".
    static std::pair<std::string, std::string> nameAndValue(std::string_view rest) {
        std::string text = trim(rest);
        while (text.size() > 1 && text[0] == '-' && text[1] != ' ') {
            const std::size_t sp = text.find(' ');
            text = sp == std::string::npos ? std::string() : trim(text.substr(sp + 1));
        }
        const std::size_t sp = text.find(' ');
        if (sp == std::string::npos) {
            return {text, {}};
        }
        std::string value = trim(text.substr(sp + 1));
        if (!value.empty() && value[0] == '=' && (value.size() == 1 || value[1] == ' ')) {
            value = trim(value.substr(1));
        }
        return {text.substr(0, sp), value};
    }

    void cmdSet(std::string_view rest, Frame& frame) {
        const auto [token, value] = nameAndValue(rest);
        if (token.empty() || token[0] != '%') {
            throw ScriptError{"/set %name value"};
        }
        globals[varName(token)] = eval(value, frame);
        host.globalsChanged();
    }

    void cmdUnset(std::string_view rest, Frame& frame) {
        bool changed = false;
        for (const std::string& token : words(rest)) {
            if (token.empty() || token[0] == '-') {
                continue;
            }
            const std::string pattern = varName(token);
            for (auto it = globals.begin(); it != globals.end();) {
                if (wildcardMatch(pattern, it->first)) {
                    it = globals.erase(it);
                    changed = true;
                } else {
                    ++it;
                }
            }
            frame.locals.erase(pattern);
        }
        if (changed) {
            host.globalsChanged();
        }
    }

    void cmdIncDec(std::string_view rest, Frame& frame, int sign) {
        const auto [token, amountText] = nameAndValue(rest);
        if (token.empty() || token[0] != '%') {
            throw ScriptError{std::string(sign > 0 ? "/inc" : "/dec") + " %name [amount]"};
        }
        const std::string name = varName(token);
        const double amount = amountText.empty() ? 1.0 : number(eval(amountText, frame)).value_or(0.0);
        auto local = frame.locals.find(name);
        if (local != frame.locals.end()) {
            local->second = formatNumber(number(local->second).value_or(0.0) + sign * amount);
            return;
        }
        std::string& value = globals[name];
        value = formatNumber(number(value).value_or(0.0) + sign * amount);
        host.globalsChanged();
    }

    std::string variable(const std::string& name, const Frame& frame) const {
        const auto local = frame.locals.find(name);
        if (local != frame.locals.end()) {
            return local->second;
        }
        const auto global = globals.find(name);
        return global == globals.end() ? std::string() : global->second;
    }

    // --- echo, timers ---------------------------------------------------------------

    void cmdEcho(const std::string& text, Frame& frame) {
        std::string window;
        std::string rest = text;
        // [-switches] [window] text. -s status, -a active; a word starting
        // with # (or the switch-less first word when it names a channel)
        // picks a window.
        if (!rest.empty() && rest[0] == '-' && rest.size() > 1 && rest[1] != ' ') {
            const std::size_t sp = rest.find(' ');
            const std::string sw = rest.substr(1, sp == std::string::npos ? std::string::npos : sp - 1);
            rest = sp == std::string::npos ? std::string() : rest.substr(sp + 1);
            if (sw.find('s') != std::string::npos) {
                window = "-s";
            } else if (sw.find('a') != std::string::npos) {
                window = "-a";
            }
        }
        if (window.empty() && !rest.empty() && (rest[0] == '#' || rest[0] == '&' || rest[0] == '@')) {
            const std::size_t sp = rest.find(' ');
            window = rest.substr(0, sp);
            rest = sp == std::string::npos ? std::string() : rest.substr(sp + 1);
        }
        host.echo(window, rest, frame.context);
    }

    void cmdTimers(std::string_view rest, Frame& frame) {
        const std::string arg = lower(trim(rest));
        if (arg == "off") {
            timers.clear();
            return;
        }
        if (timers.empty()) {
            host.echo("", "* No timers", frame.context);
            return;
        }
        for (const Timer& t : timers) {
            host.echo("",
                      "* Timer " + t.name + " " + std::to_string(t.repetitions) + "x " +
                          formatNumber(static_cast<double>(t.interval.count()) / 1000.0) + "s",
                      frame.context);
        }
    }

    void cmdTimer(std::string name, std::string_view rest, Frame& frame) {
        std::string text = trim(rest);
        if (lower(text) == "off") {
            if (name.empty()) {
                throw ScriptError{"/timer<name> off: which timer?"};
            }
            const std::string want = lower(name);
            timers.erase(std::remove_if(timers.begin(), timers.end(),
                                        [&](const Timer& t) {
                                            return wildcardMatch(want, lower(t.name));
                                        }),
                         timers.end());
            return;
        }
        bool milliseconds = false;
        while (text.size() > 1 && text[0] == '-') {
            const std::size_t sp = text.find(' ');
            const std::string sw = text.substr(1, sp == std::string::npos ? std::string::npos : sp - 1);
            milliseconds = milliseconds || sw.find('m') != std::string::npos;
            text = sp == std::string::npos ? std::string() : trim(text.substr(sp + 1));
        }
        const auto w = words(text);
        if (w.size() < 3) {
            throw ScriptError{"/timer[name] <times> <interval> <command>"};
        }
        const long long reps = integer(eval(w[0], frame), -1);
        const double interval = number(eval(w[1], frame)).value_or(-1);
        if (reps < 0 || interval < 0) {
            throw ScriptError{"/timer: times and interval are numbers"};
        }
        // The command is code, as written, and runs later with this frame's
        // variables — never a string built now and parsed then.
        std::size_t at = 0;
        for (int k = 0; k < 2; ++k) {
            at = text.find(w[static_cast<std::size_t>(k)], at) + w[static_cast<std::size_t>(k)].size();
        }
        const std::string code = trim(std::string_view(text).substr(at));
        std::vector<std::string> errors;
        Parser parser(code, currentLine, errors, frame.script);
        Block body = parser.parseBlock(Parser::Until::End);
        if (!errors.empty()) {
            throw ScriptError{"/timer: " + errors.front()};
        }
        if (name.empty()) {
            for (int n = 1;; ++n) {
                const std::string candidate = std::to_string(n);
                if (std::none_of(timers.begin(), timers.end(),
                                 [&](const Timer& t) { return t.name == candidate; })) {
                    name = candidate;
                    break;
                }
            }
        }
        timers.erase(std::remove_if(timers.begin(), timers.end(),
                                    [&](const Timer& t) { return iequals(t.name, name); }),
                     timers.end());
        Timer timer;
        timer.name = name;
        timer.repetitions = reps;
        const long long ms = static_cast<long long>(milliseconds ? interval : interval * 1000.0);
        timer.interval = std::chrono::milliseconds(std::max<long long>(ms, 10));
        timer.due = std::chrono::steady_clock::now() + timer.interval;
        timer.body = std::move(body);
        timer.frame = frame;
        timer.frame.returned.clear();
        timer.frame.isid = false;
        timers.push_back(std::move(timer));
    }

    // --- evaluation -------------------------------------------------------------------

    std::string evaluateText(std::string_view s, Frame& frame) {
        std::string out;
        bool tokenStart = true;
        std::size_t i = 0;
        while (i < s.size()) {
            const char c = s[i];
            if (c == ' ') {
                out += c;
                tokenStart = true;
                ++i;
                continue;
            }
            if (tokenStart && c == '$') {
                // "a $+ b" joins its neighbours.
                if (i + 1 < s.size() && s[i + 1] == '+' && (i + 2 == s.size() || s[i + 2] == ' ')) {
                    if (!out.empty() && out.back() == ' ') {
                        out.pop_back();
                    }
                    i += 2;
                    while (i < s.size() && s[i] == ' ') {
                        ++i;
                    }
                    tokenStart = true;
                    continue;
                }
                std::size_t next = i;
                if (auto value = identifier(s, i, next, frame)) {
                    out += *value;
                    i = next;
                    tokenStart = false;
                    checkSize(out);
                    continue;
                }
            }
            if (tokenStart && c == '%' && i + 1 < s.size() && isWordChar(s[i + 1])) {
                std::size_t j = i + 1;
                while (j < s.size() &&
                       (isWordChar(s[j]) || (s[j] == '.' && j + 1 < s.size() && isWordChar(s[j + 1])))) {
                    ++j;
                }
                out += variable(lower(s.substr(i + 1, j - i - 1)), frame);
                i = j;
                tokenStart = false;
                checkSize(out);
                continue;
            }
            out += c;
            tokenStart = false;
            ++i;
        }
        return out;
    }

    static void checkSize(const std::string& text) {
        if (text.size() > kMaxText) {
            throw ScriptError{"a value grew past " + std::to_string(kMaxText) + " bytes"};
        }
    }

    /// Splits the inside of $name( … ) into its arguments, at commas outside
    /// nested parentheses. `end` is left after the closing parenthesis.
    static std::optional<std::vector<std::string>> callArguments(std::string_view s, std::size_t open,
                                                                 std::size_t& end) {
        std::vector<std::string> args;
        int depth = 0;
        std::size_t start = open + 1;
        for (std::size_t i = open; i < s.size(); ++i) {
            if (s[i] == '(') {
                ++depth;
            } else if (s[i] == ')') {
                --depth;
                if (depth == 0) {
                    args.emplace_back(s.substr(start, i - start));
                    end = i + 1;
                    return args;
                }
            } else if (s[i] == ',' && depth == 1) {
                args.emplace_back(s.substr(start, i - start));
                start = i + 1;
            }
        }
        return std::nullopt;
    }

    /// Reads the identifier starting at s[i] == '$'. Nothing if it is not
    /// one, in which case the $ is an ordinary character.
    std::optional<std::string> identifier(std::string_view s, std::size_t i, std::size_t& next,
                                          Frame& frame) {
        std::size_t j = i + 1;
        bool required = false;
        if (j < s.size() && s[j] == '$') {
            required = true;
            ++j;
        }
        // $1 $2- $2-3 $0
        if (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j])) != 0) {
            std::size_t k = j;
            while (k < s.size() && std::isdigit(static_cast<unsigned char>(s[k])) != 0) {
                ++k;
            }
            const long long n = std::stoll(std::string(s.substr(j, k - j)));
            std::string value;
            if (k < s.size() && s[k] == '-') {
                ++k;
                std::size_t m = k;
                while (m < s.size() && std::isdigit(static_cast<unsigned char>(s[m])) != 0) {
                    ++m;
                }
                const std::size_t last = m > k ? static_cast<std::size_t>(std::stoll(std::string(s.substr(k, m - k))))
                                               : frame.args.size();
                if (n >= 1) {
                    value = join(frame.args, static_cast<std::size_t>(n - 1), last);
                }
                k = m;
            } else if (n == 0) {
                value = std::to_string(frame.args.size());
            } else if (static_cast<std::size_t>(n) <= frame.args.size()) {
                value = frame.args[static_cast<std::size_t>(n - 1)];
            }
            if (required && value.empty()) {
                throw HaltSignal{};
            }
            next = k;
            return value;
        }
        std::size_t k = j;
        if (k < s.size() && s[k] == '+') {
            ++k;  // $+(a,b)
        } else {
            while (k < s.size() && isWordChar(s[k])) {
                ++k;
            }
        }
        if (k == j) {
            return std::nullopt;
        }
        const std::string name = lower(s.substr(j, k - j));
        std::vector<std::string> rawArgs;
        bool call = false;
        if (k < s.size() && s[k] == '(') {
            std::size_t end = k;
            auto args = callArguments(s, k, end);
            if (!args) {
                throw ScriptError{"$" + name + "( has no matching )"};
            }
            rawArgs = std::move(*args);
            call = true;
            k = end;
        }
        next = k;
        std::string value;
        if (name == "iif" && call) {
            // $iif(condition, yes, no): the condition is a condition.
            if (rawArgs.size() < 2) {
                throw ScriptError{"$iif(condition, then, else)"};
            }
            const bool yes = condition(rawArgs[0], frame);
            value = yes ? evaluateText(trim(rawArgs[1]), frame)
                        : (rawArgs.size() > 2 ? evaluateText(trim(rawArgs[2]), frame) : std::string());
        } else {
            std::vector<std::string> args;
            args.reserve(rawArgs.size());
            for (const std::string& raw : rawArgs) {
                args.push_back(evaluateText(raw, frame));
            }
            value = callIdentifier(name, args, call, frame);
        }
        if (required && value.empty()) {
            throw HaltSignal{};
        }
        return value;
    }

    std::string arg(const std::vector<std::string>& args, std::size_t n) const {
        return n < args.size() ? args[n] : std::string();
    }

    std::string callIdentifier(const std::string& name, const std::vector<std::string>& a, bool call,
                               Frame& frame) {
        const Context& ctx = frame.context;
        // What the event knows first: $nick, $chan, and the rest.
        if (!call) {
            if (name == "nick") {
                return ctx.nick;
            }
            if (name == "chan") {
                return ctx.chan;
            }
            if (name == "target") {
                return ctx.window;
            }
            if (name == "address") {
                return ctx.address;
            }
            if (name == "fulladdress") {
                return ctx.address.empty() ? ctx.nick : ctx.nick + "!" + ctx.address;
            }
            const auto extra = ctx.extra.find(name);
            if (extra != ctx.extra.end()) {
                return extra->second;
            }
            if (name == "null") {
                return {};
            }
            if (name == "true") {
                return "$true";
            }
            if (name == "false") {
                return "$false";
            }
            if (name == "isid") {
                return boolText(frame.isid);
            }
            if (name == "cr") {
                return "\r";
            }
            if (name == "lf") {
                return "\n";
            }
            if (name == "crlf") {
                return "\r\n";
            }
            if (name == "tab") {
                return "\t";
            }
            if (name == "ctime") {
                return std::to_string(static_cast<long long>(std::time(nullptr)));
            }
            if (name == "ticks") {
                return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                          std::chrono::steady_clock::now().time_since_epoch())
                                          .count());
            }
        }
        if (name == "time") {
            return formatTime(std::time(nullptr), a.empty() ? "HH:nn:ss" : a[0]);
        }
        if (name == "date") {
            return formatTime(std::time(nullptr), a.empty() ? "dd/mm/yyyy" : a[0]);
        }
        if (name == "asctime") {
            const std::time_t when = a.empty() ? std::time(nullptr) : static_cast<std::time_t>(integer(a[0]));
            return formatTime(when, a.size() > 1 ? a[1] : "ddd mmm dd HH:nn:ss yyyy");
        }
        if (name == "duration") {
            return duration(integer(arg(a, 0)));
        }
        if (name == "+") {
            std::string out;
            for (const std::string& part : a) {
                out += part;
            }
            return out;
        }
        if (name == "len") {
            return std::to_string(arg(a, 0).size());
        }
        if (name == "upper") {
            return upper(arg(a, 0));
        }
        if (name == "lower") {
            return lower(arg(a, 0));
        }
        if (name == "left" || name == "right") {
            const std::string t = arg(a, 0);
            long long n = integer(arg(a, 1));
            const long long size = static_cast<long long>(t.size());
            if (n < 0) {
                n = std::max<long long>(0, size + n);
            }
            n = std::min(n, size);
            return name == "left" ? t.substr(0, static_cast<std::size_t>(n))
                                  : t.substr(static_cast<std::size_t>(size - n));
        }
        if (name == "mid") {
            const std::string t = arg(a, 0);
            long long start = integer(arg(a, 1));
            const long long size = static_cast<long long>(t.size());
            if (start < 0) {
                start = size + start + 1;
            }
            if (start < 1 || start > size) {
                return {};
            }
            const long long count = a.size() > 2 ? integer(a[2]) : size;
            if (count <= 0) {
                return {};
            }
            return t.substr(static_cast<std::size_t>(start - 1), static_cast<std::size_t>(count));
        }
        if (name == "pos" || name == "poscs") {
            const std::string t = arg(a, 0);
            const std::string sub = arg(a, 1);
            const long long nth = a.size() > 2 ? integer(a[2]) : 1;
            if (sub.empty()) {
                return {};
            }
            long long seen = 0;
            std::size_t at = 0;
            while (true) {
                const std::size_t found = name == "pos" ? ifind(t, sub, at) : t.find(sub, at);
                if (found == std::string::npos) {
                    break;
                }
                ++seen;
                if (seen == nth) {
                    return std::to_string(found + 1);
                }
                at = found + 1;
            }
            return nth == 0 ? std::to_string(seen) : std::string();
        }
        if (name == "count" || name == "countcs") {
            const std::string t = arg(a, 0);
            std::size_t total = 0;
            for (std::size_t k = 1; k < a.size(); ++k) {
                if (a[k].empty()) {
                    continue;
                }
                std::size_t at = 0;
                while (true) {
                    const std::size_t found = name == "count" ? ifind(t, a[k], at) : t.find(a[k], at);
                    if (found == std::string::npos) {
                        break;
                    }
                    ++total;
                    at = found + a[k].size();
                }
            }
            return std::to_string(total);
        }
        if (name == "replace" || name == "replacecs") {
            std::string t = arg(a, 0);
            for (std::size_t k = 1; k + 1 < a.size(); k += 2) {
                const std::string& from = a[k];
                const std::string& to = a[k + 1];
                if (from.empty()) {
                    continue;
                }
                std::string out;
                std::size_t at = 0;
                while (true) {
                    const std::size_t found = name == "replace" ? ifind(t, from, at) : t.find(from, at);
                    if (found == std::string::npos) {
                        break;
                    }
                    out += t.substr(at, found - at);
                    out += to;
                    at = found + from.size();
                    checkSize(out);
                }
                out += t.substr(at);
                t = std::move(out);
            }
            return t;
        }
        if (name == "remove" || name == "removecs") {
            std::string t = arg(a, 0);
            for (std::size_t k = 1; k < a.size(); ++k) {
                if (a[k].empty()) {
                    continue;
                }
                std::size_t found = 0;
                while ((found = name == "remove" ? ifind(t, a[k]) : t.find(a[k])) != std::string::npos) {
                    t.erase(found, a[k].size());
                }
            }
            return t;
        }
        if (name == "str") {
            const std::string t = arg(a, 0);
            const long long n = std::max<long long>(0, integer(arg(a, 1)));
            if (t.size() * static_cast<std::size_t>(n) > kMaxText) {
                throw ScriptError{"$str: too long"};
            }
            std::string out;
            for (long long k = 0; k < n; ++k) {
                out += t;
            }
            return out;
        }
        if (name == "strip") {
            return stripFormatting(arg(a, 0));
        }
        if (name == "chr") {
            const long long code = integer(arg(a, 0));
            if (code <= 0 || code > 255) {
                return {};
            }
            return std::string(1, static_cast<char>(code));
        }
        if (name == "asc") {
            const std::string t = arg(a, 0);
            return t.empty() ? std::string() : std::to_string(static_cast<unsigned char>(t[0]));
        }
        if (name == "calc") {
            const auto v = calculate(arg(a, 0));
            if (!v) {
                throw ScriptError{"$calc: cannot work out \"" + arg(a, 0) + "\""};
            }
            return formatNumber(*v);
        }
        if (name == "int") {
            return formatNumber(std::trunc(number(arg(a, 0)).value_or(0)));
        }
        if (name == "abs") {
            return formatNumber(std::fabs(number(arg(a, 0)).value_or(0)));
        }
        if (name == "floor") {
            return formatNumber(std::floor(number(arg(a, 0)).value_or(0)));
        }
        if (name == "ceil") {
            return formatNumber(std::ceil(number(arg(a, 0)).value_or(0)));
        }
        if (name == "round") {
            const double v = number(arg(a, 0)).value_or(0);
            const double scale = std::pow(10.0, static_cast<double>(std::clamp<long long>(integer(arg(a, 1)), 0, 10)));
            return formatNumber(std::round(v * scale) / scale);
        }
        if (name == "rand") {
            const std::string lo = arg(a, 0);
            const std::string hi = arg(a, 1);
            if (lo.size() == 1 && hi.size() == 1 && !number(lo) && !number(hi)) {
                const int x = static_cast<unsigned char>(lo[0]);
                const int y = static_cast<unsigned char>(hi[0]);
                return std::string(
                    1, static_cast<char>(std::uniform_int_distribution<int>(std::min(x, y), std::max(x, y))(rng)));
            }
            const long long x = integer(lo);
            const long long y = integer(hi);
            return std::to_string(
                std::uniform_int_distribution<long long>(std::min(x, y), std::max(x, y))(rng));
        }
        if (name == "gettok") {
            const auto toks = tokens(arg(a, 0), tokenChar(arg(a, 2)));
            if (integer(arg(a, 1)) == 0 && trim(arg(a, 1)) == "0") {
                return std::to_string(toks.size());
            }
            const auto range = tokenRange(arg(a, 1), toks.size());
            if (!range) {
                return {};
            }
            return join(toks, range->first, range->second, std::string(1, tokenChar(arg(a, 2))));
        }
        if (name == "numtok") {
            return std::to_string(tokens(arg(a, 0), tokenChar(arg(a, 1))).size());
        }
        if (name == "addtok" || name == "addtokcs") {
            const char c = tokenChar(arg(a, 2));
            auto toks = tokens(arg(a, 0), c);
            const std::string tok = arg(a, 1);
            const bool present = std::any_of(toks.begin(), toks.end(), [&](const std::string& t) {
                return name == "addtok" ? iequals(t, tok) : t == tok;
            });
            if (!present && !tok.empty()) {
                toks.push_back(tok);
            }
            return joinTokens(toks, c);
        }
        if (name == "deltok") {
            const char c = tokenChar(arg(a, 2));
            auto toks = tokens(arg(a, 0), c);
            if (const auto range = tokenRange(arg(a, 1), toks.size())) {
                toks.erase(toks.begin() + static_cast<long>(range->first),
                           toks.begin() + static_cast<long>(range->second));
            }
            return joinTokens(toks, c);
        }
        if (name == "istok" || name == "istokcs") {
            const auto toks = tokens(arg(a, 0), tokenChar(arg(a, 2)));
            const std::string tok = arg(a, 1);
            return boolText(std::any_of(toks.begin(), toks.end(), [&](const std::string& t) {
                return name == "istok" ? iequals(t, tok) : t == tok;
            }));
        }
        if (name == "findtok" || name == "findtokcs") {
            const auto toks = tokens(arg(a, 0), tokenChar(arg(a, 3)));
            const std::string tok = arg(a, 1);
            const long long nth = integer(arg(a, 2), 1);
            long long seen = 0;
            for (std::size_t k = 0; k < toks.size(); ++k) {
                if (name == "findtok" ? iequals(toks[k], tok) : toks[k] == tok) {
                    ++seen;
                    if (seen == nth) {
                        return std::to_string(k + 1);
                    }
                }
            }
            return nth == 0 ? std::to_string(seen) : std::string();
        }
        if (name == "matchtok") {
            const char c = tokenChar(arg(a, 3));
            const auto toks = tokens(arg(a, 0), c);
            const std::string part = arg(a, 1);
            const long long nth = integer(arg(a, 2), 1);
            std::vector<std::string> found;
            for (const std::string& t : toks) {
                if (ifind(t, part) != std::string::npos) {
                    found.push_back(t);
                }
            }
            if (nth == 0) {
                return std::to_string(found.size());
            }
            return nth >= 1 && static_cast<std::size_t>(nth) <= found.size()
                       ? found[static_cast<std::size_t>(nth - 1)]
                       : std::string();
        }
        if (name == "instok" || name == "puttok") {
            const char c = tokenChar(arg(a, 3));
            auto toks = tokens(arg(a, 0), c);
            long long n = integer(arg(a, 2));
            if (n < 0) {
                n = static_cast<long long>(toks.size()) + n + 1;
            }
            if (name == "instok") {
                n = std::clamp<long long>(n, 1, static_cast<long long>(toks.size()) + 1);
                toks.insert(toks.begin() + (n - 1), arg(a, 1));
            } else if (n >= 1 && static_cast<std::size_t>(n) <= toks.size()) {
                toks[static_cast<std::size_t>(n - 1)] = arg(a, 1);
            }
            return joinTokens(toks, c);
        }
        if (name == "remtok" || name == "remtokcs") {
            const char c = tokenChar(arg(a, 3));
            auto toks = tokens(arg(a, 0), c);
            const std::string tok = arg(a, 1);
            const long long nth = integer(arg(a, 2), 1);
            long long seen = 0;
            for (auto it = toks.begin(); it != toks.end();) {
                if (name == "remtok" ? iequals(*it, tok) : *it == tok) {
                    ++seen;
                    if (nth == 0 || seen == nth) {
                        it = toks.erase(it);
                        continue;
                    }
                }
                ++it;
            }
            return joinTokens(toks, c);
        }
        if (name == "sorttok") {
            const char c = tokenChar(arg(a, 1));
            auto toks = tokens(arg(a, 0), c);
            const std::string how = lower(arg(a, 2));
            if (how.find('n') != std::string::npos) {
                std::stable_sort(toks.begin(), toks.end(), [](const std::string& x, const std::string& y) {
                    return number(x).value_or(0) < number(y).value_or(0);
                });
            } else {
                std::stable_sort(toks.begin(), toks.end(),
                                 [](const std::string& x, const std::string& y) { return lower(x) < lower(y); });
            }
            if (how.find('r') != std::string::npos) {
                std::reverse(toks.begin(), toks.end());
            }
            return joinTokens(toks, c);
        }
        if (name == "regex") {
            return std::to_string(regexMatch(arg(a, 0), arg(a, 1)));
        }
        if (name == "regml") {
            const long long n = integer(arg(a, 0));
            if (n == 0) {
                return std::to_string(regml.size());
            }
            return n >= 1 && static_cast<std::size_t>(n) <= regml.size() ? regml[static_cast<std::size_t>(n - 1)]
                                                                            : std::string();
        }
        if (name == "var") {
            return variable(varName(arg(a, 0)), frame);
        }

        // An alias called as an identifier.
        if (const FoundAlias found = findAlias(name, frame.script); found.second != nullptr) {
            return callAlias(*found.second, a, ctx, true, frame.depth);
        }
        if (auto answer = host.identifier(name, a, ctx)) {
            return *answer;
        }
        return {};
    }

    /// $regex(text, /pattern/flags): 1 if it matches, 0 if not; what it
    /// captured is left for $regml.
    int regexMatch(const std::string& text, const std::string& spec) {
        regml.clear();
        const auto re = compileRegex(spec);
        if (!re) {
            throw ScriptError{"$regex: not a valid expression: " + spec};
        }
        const std::string subject = text.substr(0, kMaxRegexInput);
        std::smatch match;
        if (!std::regex_search(subject, match, *re)) {
            return 0;
        }
        for (std::size_t k = 1; k < match.size(); ++k) {
            regml.push_back(match[k].str());
        }
        return 1;
    }

    static std::optional<std::regex> compileRegex(std::string_view spec, bool forceIcase = false) {
        std::string pattern(spec);
        bool icase = forceIcase;
        if (pattern.size() >= 2 && pattern[0] == '/') {
            const std::size_t close = pattern.rfind('/');
            if (close > 0) {
                const std::string flags = pattern.substr(close + 1);
                icase = icase || flags.find('i') != std::string::npos;
                pattern = pattern.substr(1, close - 1);
            }
        }
        try {
            auto flags = std::regex::ECMAScript;
            if (icase) {
                flags |= std::regex::icase;
            }
            return std::regex(pattern, flags);
        } catch (const std::regex_error&) {
            return std::nullopt;
        }
    }

    // --- conditions -----------------------------------------------------------------

    bool condition(std::string_view text, Frame& frame) {
        const auto toks = tokenizeCondition(text);
        std::size_t pos = 0;
        const bool result = orExpr(toks, pos, frame);
        if (pos != toks.size()) {
            throw ScriptError{"cannot make sense of the condition (" + std::string(text) + ")"};
        }
        return result;
    }

    bool orExpr(const std::vector<CondToken>& t, std::size_t& pos, Frame& frame) {
        bool value = andExpr(t, pos, frame);
        while (pos < t.size() && t[pos].kind == CondToken::Kind::Or) {
            ++pos;
            if (value) {
                skipOperand(t, pos);  // short circuit, but keep reading
                while (pos < t.size() && t[pos].kind == CondToken::Kind::And) {
                    ++pos;
                    skipOperand(t, pos);
                }
            } else {
                value = andExpr(t, pos, frame);
            }
        }
        return value;
    }

    bool andExpr(const std::vector<CondToken>& t, std::size_t& pos, Frame& frame) {
        bool value = unaryExpr(t, pos, frame);
        while (pos < t.size() && t[pos].kind == CondToken::Kind::And) {
            ++pos;
            if (!value) {
                skipOperand(t, pos);
            } else {
                value = unaryExpr(t, pos, frame);
            }
        }
        return value;
    }

    /// Steps over one operand without evaluating it: what && and || need to
    /// not run the side that does not count.
    static void skipOperand(const std::vector<CondToken>& t, std::size_t& pos) {
        while (pos < t.size() && t[pos].kind == CondToken::Kind::Not) {
            ++pos;
        }
        if (pos < t.size() && t[pos].kind == CondToken::Kind::Open) {
            int depth = 0;
            for (; pos < t.size(); ++pos) {
                if (t[pos].kind == CondToken::Kind::Open) {
                    ++depth;
                } else if (t[pos].kind == CondToken::Kind::Close && --depth == 0) {
                    ++pos;
                    return;
                }
            }
            return;
        }
        while (pos < t.size() && t[pos].kind == CondToken::Kind::Word) {
            ++pos;
        }
    }

    bool unaryExpr(const std::vector<CondToken>& t, std::size_t& pos, Frame& frame) {
        if (pos < t.size() && t[pos].kind == CondToken::Kind::Not) {
            ++pos;
            return !unaryExpr(t, pos, frame);
        }
        if (pos < t.size() && t[pos].kind == CondToken::Kind::Open) {
            ++pos;
            const bool value = orExpr(t, pos, frame);
            if (pos >= t.size() || t[pos].kind != CondToken::Kind::Close) {
                throw ScriptError{"a ( in a condition has no matching )"};
            }
            ++pos;
            return value;
        }
        return comparison(t, pos, frame);
    }

    bool comparison(const std::vector<CondToken>& t, std::size_t& pos, Frame& frame) {
        std::vector<std::string> left;
        std::vector<std::string> right;
        std::string op;
        bool negated = false;
        for (; pos < t.size() && t[pos].kind == CondToken::Kind::Word; ++pos) {
            if (op.empty()) {
                const auto [found, neg] = asOperator(t[pos].text);
                if (!found.empty() && !left.empty()) {
                    op = found;
                    negated = neg;
                    continue;
                }
                left.push_back(t[pos].text);
            } else {
                right.push_back(t[pos].text);
            }
        }
        if (left.empty() && op.empty()) {
            throw ScriptError{"an empty condition"};
        }
        const std::string l = evaluateText(join(left, 0, left.size()), frame);
        if (op.empty()) {
            return truthy(l);
        }
        const std::string r = evaluateText(join(right, 0, right.size()), frame);
        const bool result = compare(op, l, r, frame);
        return negated ? !result : result;
    }

    bool compare(const std::string& op, const std::string& l, const std::string& r, Frame& frame) {
        const auto ln = number(l);
        const auto rn = number(r);
        if (op == "==") {
            return iequals(l, r);
        }
        if (op == "!=") {
            return !iequals(l, r);
        }
        if (op == "===") {
            return l == r;
        }
        if (op == "!==") {
            return l != r;
        }
        if (op == "<" || op == ">" || op == "<=" || op == ">=") {
            int cmp = 0;
            if (ln && rn) {
                cmp = *ln < *rn ? -1 : (*ln > *rn ? 1 : 0);
            } else {
                const std::string a = lower(l);
                const std::string b = lower(r);
                cmp = a < b ? -1 : (a > b ? 1 : 0);
            }
            return op == "<" ? cmp < 0 : op == ">" ? cmp > 0 : op == "<=" ? cmp <= 0 : cmp >= 0;
        }
        if (op == "//" || op == "\\\\") {
            const bool multiple = ln && rn && *ln != 0 && std::fmod(*rn, *ln) == 0;
            return op == "//" ? multiple : !multiple;
        }
        if (op == "isin") {
            return ifind(r, l) != std::string::npos;
        }
        if (op == "isincs") {
            return r.find(l) != std::string::npos;
        }
        if (op == "iswm") {
            return wildcardMatch(l, r);
        }
        if (op == "iswmcs") {
            return wildcard(l, r, true);
        }
        if (op == "isnum") {
            if (!ln) {
                return false;
            }
            if (r.empty()) {
                return true;
            }
            const std::size_t dash = r.find('-', 1);
            const double lo = number(r.substr(0, dash)).value_or(*ln);
            const double hi = dash == std::string::npos ? lo : number(r.substr(dash + 1)).value_or(*ln);
            return *ln >= lo && *ln <= hi;
        }
        const auto every = [&](int (*test)(int)) {
            return !l.empty() && std::all_of(l.begin(), l.end(), [&](char c) {
                return test(static_cast<unsigned char>(c)) != 0;
            });
        };
        if (op == "isletter") {
            if (!r.empty()) {
                return l.size() == 1 && r.find(l) != std::string::npos;
            }
            return l.size() == 1 && std::isalpha(static_cast<unsigned char>(l[0])) != 0;
        }
        if (op == "isalnum") {
            return every(std::isalnum);
        }
        if (op == "isalpha") {
            return every(std::isalpha);
        }
        if (op == "islower") {
            return every(std::islower);
        }
        if (op == "isupper") {
            return every(std::isupper);
        }
        if (auto answer = host.condition(op, l, r, frame.context)) {
            return *answer;
        }
        throw ScriptError{"the client cannot answer \"" + op + "\" here"};
    }

    // --- events ---------------------------------------------------------------------

    bool whereMatches(const Handler& h, const Context& ctx) const {
        switch (h.where) {
        case Where::Any:
            return true;
        case Where::Channel:
            return !ctx.chan.empty();
        case Where::Private:
            return ctx.chan.empty();
        case Where::Channels:
            return std::any_of(h.channels.begin(), h.channels.end(),
                               [&](const std::string& c) { return iequals(c, ctx.chan); });
        }
        return false;
    }

    bool matchMatches(const Handler& h, std::string_view text, Frame& frame) {
        if (h.match.empty() || h.match == "*") {
            return true;
        }
        if (h.regex) {
            const auto re = compileRegex(h.match);
            if (!re) {
                return false;
            }
            const std::string subject(text.substr(0, kMaxRegexInput));
            std::smatch match;
            if (!std::regex_search(subject, match, *re)) {
                return false;
            }
            regml.clear();
            for (std::size_t k = 1; k < match.size(); ++k) {
                regml.push_back(match[k].str());
            }
            return true;
        }
        // A match with $ or % in it is worked out each time: *$me* .
        if (h.match.find('$') != std::string::npos || h.match.find('%') != std::string::npos) {
            return wildcardMatch(evaluateText(h.match, frame), text);
        }
        return wildcardMatch(h.match, text);
    }
};

// --- loading ----------------------------------------------------------------------

namespace {

/// Removes /* … */ comment blocks (each starting a line), keeping the line
/// breaks so that line numbers still count right.
std::string stripBlockComments(std::string_view source) {
    std::string out;
    out.reserve(source.size());
    bool inComment = false;
    std::size_t i = 0;
    while (i < source.size()) {
        std::size_t eol = source.find('\n', i);
        if (eol == std::string_view::npos) {
            eol = source.size();
        }
        const std::string_view line = source.substr(i, eol - i);
        const std::string t = trim(line);
        if (!inComment && t.rfind("/*", 0) == 0) {
            inComment = t.size() < 4 || t.substr(t.size() - 2) != "*/";
        } else if (inComment) {
            if (t.size() >= 2 && t.substr(t.size() - 2) == "*/") {
                inComment = false;
            }
        } else {
            out += line;
        }
        if (eol < source.size()) {
            out += '\n';
        }
        i = eol + 1;
    }
    return out;
}

}  // namespace

Engine::Engine(Host& host) : impl_(std::make_unique<Impl>(host)) {}
Engine::~Engine() = default;

Engine::LoadResult Engine::load(const std::string& name, std::string_view rawSource) {
    LoadResult result;
    Script script;
    script.name = name;
    const std::string source = stripBlockComments(rawSource);
    Parser parser(source, 1, result.errors, name);

    while (true) {
        parser.skipSpaces();
        if (parser.atEnd()) {
            break;
        }
        const std::size_t lineStart = parser.position();
        const int line = parser.line();
        std::size_t eol = source.find('\n', lineStart);
        if (eol == std::string::npos) {
            eol = source.size();
        }
        const std::string head = source.substr(lineStart, eol - lineStart);
        const std::string word = lower(parser.peekWord());

        if (word.empty() || word[0] == ';' || word[0] == '#') {
            // A comment, or a "#group on|end" line: groups are always on.
            parser.setPosition(eol);
            continue;
        }

        if (word == "alias") {
            parser.setPosition(lineStart + 5);
            parser.skipBlanks();
            Alias alias;
            alias.script = name;
            std::string aliasName = parser.peekWord();
            if (lower(aliasName) == "-l") {
                alias.local = true;
                parser.setPosition(parser.position() + 2);
                parser.skipBlanks();
                aliasName = parser.peekWord();
            }
            if (aliasName.empty() || aliasName == "{") {
                parser.error("alias with no name");
                parser.setPosition(eol);
                continue;
            }
            parser.setPosition(parser.position() + aliasName.size());
            alias.name = lower(aliasName);
            parser.skipBlanks();
            if (parser.standalone('{')) {
                parser.setPosition(parser.position() + 1);
                alias.body = parser.parseBlock(Parser::Until::Brace);
            } else {
                alias.body = parser.parseBlock(Parser::Until::LineEnd);
            }
            script.aliases.push_back(std::move(alias));
            continue;
        }

        if (word == "on" || word == "raw") {
            // on <level>:<EVENT>[:<match>][:<where>]:<commands>
            // raw <numeric>:<match>:<commands>
            const bool raw = word == "raw";
            std::size_t p = lineStart + word.size();
            while (p < source.size() && isBlank(source[p])) {
                ++p;
            }
            const auto field = [&]() -> std::optional<std::string> {
                const std::size_t colon = source.find(':', p);
                if (colon == std::string::npos || colon > eol) {
                    return std::nullopt;
                }
                std::string f = source.substr(p, colon - p);
                p = colon + 1;
                return f;
            };
            Handler handler;
            handler.script = name;
            handler.line = line;
            bool ok = true;
            if (raw) {
                handler.event = "RAW";
                const auto numeric = field();
                const auto match = numeric ? field() : std::nullopt;
                ok = numeric && match;
                if (ok) {
                    handler.numeric = trim(*numeric);
                    handler.match = *match;
                    handler.matchSpec = *match;
                }
            } else {
                const auto level = field();
                const auto event = level ? field() : std::nullopt;
                ok = level && event;
                if (ok) {
                    handler.event = upper(trim(*event));
                    const auto shape = eventShape(handler.event);
                    if (!shape) {
                        parser.error("no event called " + handler.event);
                        ok = false;
                    } else {
                        if (shape->match) {
                            const auto m = field();
                            ok = ok && m.has_value();
                            if (m) {
                                handler.matchSpec = *m;
                                handler.match = *m;
                                handler.regex = level->find('$') != std::string::npos;
                            }
                        }
                        if (ok && shape->where) {
                            const auto w = field();
                            ok = w.has_value();
                            if (w) {
                                handler.whereSpec = trim(*w);
                                const std::string spec = handler.whereSpec;
                                if (spec == "*" || spec.empty()) {
                                    handler.where = Where::Any;
                                } else if (spec == "#") {
                                    handler.where = Where::Channel;
                                } else if (spec == "?") {
                                    handler.where = Where::Private;
                                } else {
                                    handler.where = Where::Channels;
                                    handler.channels = tokens(spec, ',');
                                }
                            }
                        }
                    }
                }
            }
            if (!ok) {
                if (result.errors.empty() || result.errors.back().find(":" + std::to_string(line) + ":") == std::string::npos) {
                    parser.error("cannot read this " + word + " line: " + trim(head));
                }
                // Skip it, and its block if it opened one.
                parser.setPosition(lineStart);
                const std::string t = trim(head);
                parser.setPosition(eol);
                if (!t.empty() && t.back() == '{') {
                    int depth = 1;
                    std::size_t q = eol;
                    while (q < source.size() && depth > 0) {
                        if (source[q] == '{') {
                            ++depth;
                        } else if (source[q] == '}') {
                            --depth;
                        }
                        ++q;
                    }
                    parser.setPosition(q);
                }
                continue;
            }
            parser.setPosition(p);
            parser.skipBlanks();
            if (parser.opensBody()) {
                parser.setPosition(parser.position() + 1);
                handler.body = parser.parseBlock(Parser::Until::Brace);
            } else {
                handler.body = parser.parseBlock(Parser::Until::LineEnd);
            }
            script.handlers.push_back(std::move(handler));
            continue;
        }

        if (word == "menu" || word == "dialog" || word == "ctcp") {
            parser.error(word + " sections are not supported yet; skipped");
        } else {
            parser.error("expected alias, on or raw, found \"" + parser.peekWord() + "\"");
        }
        // Skip the line, and the block it opens.
        parser.setPosition(eol);
        const std::string t = trim(head);
        if (!t.empty() && t.back() == '{') {
            int depth = 1;
            std::size_t q = eol;
            while (q < source.size() && depth > 0) {
                if (source[q] == '{') {
                    ++depth;
                } else if (source[q] == '}') {
                    --depth;
                }
                ++q;
            }
            parser.setPosition(q);
        }
    }

    // menu/dialog/ctcp are warnings, not reasons to refuse the rest.
    const bool fatal = std::any_of(result.errors.begin(), result.errors.end(), [](const std::string& e) {
        return e.find("not supported yet") == std::string::npos;
    });
    result.ok = !fatal;
    if (!result.ok) {
        return result;
    }
    result.aliases = script.aliases.size();
    result.handlers = script.handlers.size();
    auto installed = std::make_shared<const Script>(std::move(script));
    const auto existing = std::find_if(impl_->scripts.begin(), impl_->scripts.end(),
                                       [&](const auto& s) { return s->name == name; });
    if (existing != impl_->scripts.end()) {
        *existing = std::move(installed);
    } else {
        impl_->scripts.push_back(std::move(installed));
    }
    return result;
}

bool Engine::unload(std::string_view name) {
    const auto it = std::find_if(impl_->scripts.begin(), impl_->scripts.end(),
                                 [&](const auto& s) { return s->name == name; });
    if (it == impl_->scripts.end()) {
        return false;
    }
    impl_->scripts.erase(it);
    return true;
}

bool Engine::isLoaded(std::string_view name) const {
    return std::any_of(impl_->scripts.begin(), impl_->scripts.end(),
                       [&](const auto& s) { return s->name == name; });
}

std::vector<std::string> Engine::scripts() const {
    std::vector<std::string> out;
    for (const auto& s : impl_->scripts) {
        out.push_back(s->name);
    }
    return out;
}

bool Engine::hasAlias(std::string_view name) const {
    const std::string want = lower(name);
    for (const auto& s : impl_->scripts) {
        for (const Alias& a : s->aliases) {
            if (a.name == want && !a.local) {
                return true;
            }
        }
    }
    return false;
}

std::vector<std::string> Engine::describeAliases() const {
    std::vector<std::string> out;
    for (const auto& s : impl_->scripts) {
        for (const Alias& a : s->aliases) {
            out.push_back(a.name + (a.local ? " (local, " : " (") + s->name + ")");
        }
    }
    return out;
}

std::vector<std::string> Engine::describeHandlers() const {
    std::vector<std::string> out;
    for (const auto& s : impl_->scripts) {
        for (const Handler& h : s->handlers) {
            std::string d = h.event == "RAW" ? "raw " + h.numeric + ":" + h.matchSpec : "on " + h.event;
            if (h.event != "RAW" && !h.matchSpec.empty()) {
                d += ":" + h.matchSpec;
            }
            if (!h.whereSpec.empty()) {
                d += ":" + h.whereSpec;
            }
            out.push_back(d + " (" + s->name + ":" + std::to_string(h.line) + ")");
        }
    }
    return out;
}

bool Engine::fire(std::string_view eventName, const Context& context, std::string_view text,
                  std::string_view onlyScript) {
    Impl& im = *impl_;
    const std::string event = upper(eventName);
    const bool savedHaltdef = im.haltdef;
    im.haltdef = false;
    bool halted = false;
    // Copied: a handler may /unload or /load (and so change the list).
    const auto loaded = im.scripts;
    for (const auto& held : loaded) {
        const Script& script = *held;
        if (!onlyScript.empty() && script.name != onlyScript) {
            continue;
        }
        for (const Handler& handler : script.handlers) {
            if (handler.event != event) {
                continue;
            }
            if (event == "RAW") {
                const auto numeric = context.extra.find("numeric");
                const std::string code = numeric == context.extra.end() ? std::string() : numeric->second;
                if (handler.numeric != "*" && !iequals(handler.numeric, code)) {
                    continue;
                }
            }
            if (!im.whereMatches(handler, context)) {
                continue;
            }
            Frame frame;
            frame.context = context;
            frame.args = context.args;
            frame.script = script.name;
            bool matched = false;
            try {
                matched = im.matchMatches(handler, text, frame);
            } catch (const ScriptError&) {
                matched = false;
            } catch (const Impl::HaltSignal&) {
                matched = false;
            }
            if (!matched) {
                continue;
            }
            const Flow flow = im.runTop(handler.body, frame);
            if (flow == Flow::Halt) {
                halted = true;
            }
            break;  // only the first matching handler of each script
        }
    }
    halted = halted || im.haltdef;
    im.haltdef = savedHaltdef;
    return halted;
}

bool Engine::knowsCommand(std::string_view name) const {
    const std::string n = lower(name);
    return Impl::isInternal(n) || hasAlias(n);
}

bool Engine::runCommand(std::string_view name, std::string_view args, const Context& context,
                        bool evaluate) {
    Impl& im = *impl_;
    std::string n = lower(name);
    while (!n.empty() && (n[0] == '/' || n[0] == '.')) {
        n.erase(0, 1);
    }
    if (!knowsCommand(n)) {
        return false;
    }
    Frame frame;
    frame.context = context;
    frame.args = context.args;
    frame.literal = !evaluate;
    frame.script = "typed";
    const int outerDepth = im.runDepth;
    if (outerDepth == 0) {
        im.steps = 0;
    }
    ++im.runDepth;
    im.currentScript = "typed";
    im.currentLine = 1;
    try {
        if (Impl::isInternal(n)) {
            (void)im.dispatch(n, args, frame, false);
        } else if (const auto found = im.findAlias(n, std::string()); found.second != nullptr) {
            // A typed alias's arguments are words, taken as typed or, after
            // "//", evaluated — and then they are only arguments.
            im.callAlias(*found.second, words(evaluate ? im.evaluateText(args, frame) : std::string(args)), context,
                         false, 0);
        }
    } catch (const ScriptError& e) {
        im.host.error(im.currentScript + ":" + std::to_string(im.currentLine) + ": " + e.message, context);
    } catch (const Impl::HaltSignal&) {
    }
    im.runDepth = outerDepth;
    return true;
}

bool Engine::execute(std::string_view code, const Context& context) {
    Impl& im = *impl_;
    std::vector<std::string> errors;
    Parser parser(code, 1, errors, "code");
    const Block body = parser.parseBlock(Parser::Until::End);
    if (!errors.empty()) {
        for (const std::string& e : errors) {
            im.host.error(e, context);
        }
        return false;
    }
    Frame frame;
    frame.context = context;
    frame.args = context.args;
    frame.script = "code";
    (void)im.runTop(body, frame);
    return true;
}

std::string Engine::evaluate(std::string_view text, const Context& context) {
    Impl& im = *impl_;
    Frame frame;
    frame.context = context;
    frame.args = context.args;
    try {
        return im.evaluateText(text, frame);
    } catch (const ScriptError& e) {
        im.host.error(e.message, context);
    } catch (const Impl::HaltSignal&) {
    }
    return {};
}

const std::map<std::string, std::string>& Engine::globals() const {
    return impl_->globals;
}

void Engine::setGlobals(std::map<std::string, std::string> globals) {
    impl_->globals = std::move(globals);
}

std::string Engine::formatGlobals(const std::map<std::string, std::string>& globals) {
    std::string out;
    for (const auto& [name, value] : globals) {
        std::string v = value;
        // One per line: a value cannot carry the line break that ends it.
        std::replace(v.begin(), v.end(), '\n', ' ');
        std::replace(v.begin(), v.end(), '\r', ' ');
        out += "%" + name + " " + v + "\n";
    }
    return out;
}

std::map<std::string, std::string> Engine::parseGlobals(std::string_view text) {
    std::map<std::string, std::string> out;
    for (const std::string& line : tokens(text, '\n')) {
        if (line.size() < 2 || line[0] != '%') {
            continue;
        }
        const std::size_t sp = line.find(' ');
        const std::string name = lower(line.substr(1, sp == std::string::npos ? std::string::npos : sp - 1));
        if (!name.empty()) {
            out[name] = sp == std::string::npos ? std::string() : line.substr(sp + 1);
        }
    }
    return out;
}

void Engine::runTimers(std::chrono::steady_clock::time_point now) {
    Impl& im = *impl_;
    // Collect first: a timer's body may set or stop timers.
    std::vector<std::string> due;
    for (const Timer& t : im.timers) {
        if (t.due <= now) {
            due.push_back(t.name);
        }
    }
    for (const std::string& name : due) {
        auto it = std::find_if(im.timers.begin(), im.timers.end(),
                               [&](const Timer& t) { return t.name == name; });
        if (it == im.timers.end() || it->due > now) {
            continue;
        }
        Block body = it->body;
        Frame frame = it->frame;
        if (it->repetitions == 1) {
            im.timers.erase(it);
        } else {
            if (it->repetitions > 1) {
                --it->repetitions;
            }
            it->due = now + it->interval;
        }
        (void)im.runTop(body, frame);
    }
}

std::optional<std::chrono::steady_clock::time_point> Engine::nextTimer() const {
    std::optional<std::chrono::steady_clock::time_point> next;
    for (const Timer& t : impl_->timers) {
        if (!next || t.due < *next) {
            next = t.due;
        }
    }
    return next;
}

void Engine::stopTimers(std::uintptr_t connection) {
    auto& timers = impl_->timers;
    timers.erase(std::remove_if(timers.begin(), timers.end(),
                                [&](const Timer& t) { return t.frame.context.connection == connection; }),
                 timers.end());
}

void Engine::setStepLimit(std::size_t steps) {
    impl_->stepLimit = steps;
}

}  // namespace miracle::script
