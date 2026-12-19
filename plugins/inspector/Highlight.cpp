#include "Highlight.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <unordered_set>

namespace tn::inspect::hl {
namespace {

constexpr size_t npos = std::string_view::npos;
constexpr size_t kMaxCode = 4u * 1024u * 1024u;  // longer code is left plain

char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool IsAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IdStart(char c) { return IsAlpha(c) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool IdChar(char c) { return IdStart(c) || IsDigit(c); }
bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

std::string LowerString(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = Lower(c);
    return out;
}

bool StartsAt(std::string_view s, size_t i, std::string_view what) { return s.size() - i >= what.size() && s.substr(i, what.size()) == what; }

class Out {
public:
    explicit Out(std::vector<Span>& spans) : spans_(spans) {}
    void Add(size_t a, size_t b, Token t) {
        if (b <= a || t == Token::Plain) return;
        if (!spans_.empty() && spans_.back().token == t && spans_.back().start + spans_.back().length == a) {
            spans_.back().length += b - a;
            return;
        }
        spans_.push_back(Span{a, b - a, t});
    }

private:
    std::vector<Span>& spans_;
};

// A quoted string from s[i] (the quote): where it ends. Doubled quotes stay inside it; `escape` escapes the next
// character; it ends at the line's end unless `multiline`.
size_t StringEnd(std::string_view s, size_t i, char quote, char escape, bool multiline) {
    size_t j = i + 1;
    while (j < s.size()) {
        const char c = s[j];
        if (escape && c == escape && j + 1 < s.size()) {
            j += 2;
            continue;
        }
        if (c == quote) {
            if (j + 1 < s.size() && s[j + 1] == quote && !escape) {
                j += 2;
                continue;
            }
            return j + 1;
        }
        if (c == '\n' && !multiline) return j;
        ++j;
    }
    return j;
}

size_t NumberEnd(std::string_view s, size_t i) {
    size_t j = i;
    if (s[j] == '0' && j + 1 < s.size() && std::strchr("xXbBoO", s[j + 1])) {
        j += 2;
        while (j < s.size() && (IdChar(s[j]))) ++j;
        return j;
    }
    while (j < s.size() && (IsDigit(s[j]) || s[j] == '_' || s[j] == '.')) {
        if (s[j] == '.' && j + 1 < s.size() && s[j + 1] == '.') break;  // a range, 1..2
        ++j;
    }
    if (j < s.size() && (s[j] == 'e' || s[j] == 'E') && j + 1 < s.size() &&
        (IsDigit(s[j + 1]) || ((s[j + 1] == '+' || s[j + 1] == '-') && j + 2 < s.size() && IsDigit(s[j + 2])))) {
        j += 2;
        while (j < s.size() && IsDigit(s[j])) ++j;
    }
    while (j < s.size() && IdChar(s[j])) ++j;  // suffixes: 10u, 1.5f, 100ms
    return j;
}

// --- Languages read by the general lexer

struct Lang {
    const char* names;
    const char* keywords;
    const char* types;
    const char* literals;
    const char* lineComments;  // separated by spaces
    const char* blockComments; // open close open close ...
    const char* quotes;
    char escape;               // in strings
    bool caseInsensitive;
    bool hashAtWordStart;      // # starts a comment only at the start of a word (shells)
    bool preprocessor;         // # at the start of a line is a directive
    char variable;             // $x, @x
    bool decorators;           // @name
    bool tripleQuotes;
    bool multilineStrings;
    bool dashWords;            // PowerShell's Verb-Noun, -Parameter and -eq
    bool macros;               // name! (Rust)
    bool capitalTypes;         // CamelCase names are types
    const char* stringPrefixes;  // letters that may lead a quote: r"..", f"..", @"..", $".."
};

const Lang kLangs[] = {
    {"c h",
     "auto break case const continue default do else enum extern for goto if inline register restrict return sizeof static "
     "struct switch typedef union volatile while _Alignas _Alignof _Atomic _Generic _Noreturn _Static_assert _Thread_local",
     "void char short int long float double signed unsigned bool _Bool size_t ssize_t ptrdiff_t int8_t int16_t int32_t int64_t "
     "uint8_t uint16_t uint32_t uint64_t intptr_t uintptr_t wchar_t FILE",
     "true false NULL", "//", "/* */", "\"'", '\\', false, false, true, 0, false, false, false, false, false, false, "LuU"},
    {"cpp c++ cc cxx hpp hxx hh ino cu cuda",
     "alignas alignof asm auto break case catch class co_await co_return co_yield concept const consteval constexpr constinit "
     "const_cast continue decltype default delete do dynamic_cast else enum explicit export extern final for friend goto if "
     "import inline module mutable namespace new noexcept operator override private protected public register "
     "reinterpret_cast requires return sizeof static static_assert static_cast struct switch template this thread_local "
     "throw try typedef typeid typename union using virtual volatile while",
     "void bool char char8_t char16_t char32_t wchar_t short int long float double signed unsigned size_t ssize_t ptrdiff_t "
     "int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t intptr_t uintptr_t std string string_view vector map "
     "unordered_map set unique_ptr shared_ptr optional",
     "true false nullptr NULL", "//", "/* */", "\"'", '\\', false, false, true, 0, false, false, false, false, false, false, "LuUR"},
    {"cs csharp c#",
     "abstract as base break case catch checked class const continue default delegate do else enum event explicit extern "
     "finally fixed for foreach goto if implicit in interface internal is lock namespace new operator out override params "
     "private protected public readonly ref return sealed sizeof stackalloc static struct switch this throw try typeof "
     "unchecked unsafe using virtual volatile while var async await record init get set yield nameof when where with",
     "bool byte char decimal double float int long object sbyte short string uint ulong ushort void dynamic nint nuint",
     "true false null", "//", "/* */", "\"'", '\\', false, false, true, 0, false, false, false, false, false, true, "@$"},
    {"java",
     "abstract assert break case catch class const continue default do else enum extends final finally for goto if "
     "implements import instanceof interface native new package private protected public return static strictfp super "
     "switch synchronized this throw throws transient try volatile while var record yield sealed permits non-sealed",
     "boolean byte char double float int long short void String Object Integer Long Boolean List Map",
     "true false null", "//", "/* */", "\"'", '\\', false, false, false, 0, true, true, false, false, false, true, ""},
    {"kotlin kt kts",
     "as break class continue do else for fun if in interface is object package return super this throw try typealias "
     "typeof val var when while by catch constructor finally get import init set where abstract annotation companion "
     "const data enum external final inline inner internal lateinit open operator out override private protected public "
     "sealed suspend vararg",
     "Any Boolean Byte Char Double Float Int Long Nothing Short String Unit List Map", "true false null", "//", "/* */",
     "\"'", '\\', false, false, false, 0, true, true, false, false, false, true, ""},
    {"js javascript jsx mjs cjs node",
     "async await break case catch class const continue debugger default delete do else export extends finally for from "
     "function get if import in instanceof let new of return set static super switch this throw try typeof var void while "
     "with yield",
     "", "true false null undefined NaN Infinity", "//", "/* */", "\"'`", '\\', false, false, false, 0, false, false, false,
     false, false, false, ""},
    {"ts typescript tsx mts cts",
     "abstract as async await break case catch class const continue debugger declare default delete do else enum export "
     "extends finally for from function get if implements import in infer instanceof interface is keyof let module "
     "namespace new of private protected public readonly return satisfies set static super switch this throw try type "
     "typeof var void while with yield",
     "any bigint boolean never number object string symbol unknown void Array Promise Record Partial",
     "true false null undefined NaN Infinity", "//", "/* */", "\"'`", '\\', false, false, false, 0, true, false, false,
     false, false, true, ""},
    {"python py py3 python3 pyw gyp ipython",
     "and as assert async await break class continue def del elif else except finally for from global if import in is "
     "lambda nonlocal not or pass raise return try while with yield match case",
     "int str float bool list dict set tuple bytes bytearray object type complex frozenset range", "True False None self",
     "#", "", "\"'", '\\', false, false, false, 0, true, true, false, false, false, false, "rbfuRBFU"},
    {"powershell ps ps1 psm1 psd1 pwsh posh",
     "begin break catch class continue data define do dynamicparam else elseif end enum exit filter finally for foreach "
     "from function hidden if in param process return static switch throw trap try until using var while workflow "
     "-eq -ne -gt -ge -lt -le -like -notlike -match -notmatch -contains -notcontains -in -notin -replace -and -or -not "
     "-xor -band -bor -bnot -bxor -is -isnot -as -f -split -join -ceq -cne -clike -cmatch -creplace -ieq -ilike -imatch",
     "", "$true $false $null", "#", "<# #>", "\"'", '`', true, false, false, '$', false, false, true, true, false, false, "@"},
    {"bash sh shell zsh ksh console shellsession shell-session sh-session terminal fish",
     "if then else elif fi case esac for select while until do done in function time coproc return exit break continue "
     "local export readonly declare typeset unset shift source alias set trap eval exec let",
     "", "true false", "#", "", "\"'", '\\', false, true, false, '$', false, false, true, false, false, false, ""},
    {"bat batch cmd dosbatch",
     "echo set if else for in do goto call exit not exist defined errorlevel setlocal endlocal pushd popd shift start "
     "equ neq lss leq gtr geq cd chdir copy del dir md mkdir move rd rmdir ren type",
     "", "on off", "::", "", "\"", 0, true, false, false, '%', false, false, false, false, false, false, ""},
    {"sql mysql pgsql postgresql postgres sqlite tsql plsql",
     "select from where and or not insert into values update set delete create alter drop table index view as join inner "
     "left right outer full cross on group by order having limit offset union all distinct case when then else end is "
     "in exists between like primary key foreign references default constraint unique check begin commit rollback "
     "transaction declare return returns function procedure trigger with recursive asc desc if replace top grant revoke",
     "int integer bigint smallint tinyint decimal numeric float real double char varchar nvarchar text date time "
     "timestamp datetime boolean bool blob uuid json jsonb serial",
     "null true false", "--", "/* */", "'\"", 0, true, false, false, 0, false, false, true, false, false, false, ""},
    {"go golang",
     "break case chan const continue default defer else fallthrough for func go goto if import interface map package "
     "range return select struct switch type var",
     "bool byte complex64 complex128 error float32 float64 int int8 int16 int32 int64 rune string uint uint8 uint16 "
     "uint32 uint64 uintptr any",
     "true false nil iota", "//", "/* */", "\"'`", '\\', false, false, false, 0, false, false, false, false, false, false, ""},
    {"rust rs",
     "as async await break const continue crate dyn else enum extern fn for if impl in let loop match mod move mut pub "
     "ref return static struct super trait type unsafe use where while",
     "i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f32 f64 bool char str String Vec Option Result Box Self self",
     "true false None Some Ok Err", "//", "/* */", "\"", '\\', false, false, false, 0, false, false, false, false, true, true,
     "rb"},
    {"ruby rb gemfile rake",
     "alias and begin break case class def defined? do else elsif end ensure for if in module next not or redo rescue "
     "retry return super then undef unless until when while yield require require_relative attr_accessor attr_reader "
     "attr_writer private protected public lambda proc",
     "", "true false nil self", "#", "=begin =end", "\"'`", '\\', false, false, false, '@', false, false, true, false, false,
     true, ""},
    {"lua", "and break do else elseif end for function goto if in local not or repeat return then until while", "",
     "true false nil", "--", "--[[ ]]", "\"'", '\\', false, false, false, 0, false, false, false, false, false, false, ""},
    {"php",
     "abstract and array as break callable case catch class clone const continue declare default do echo else elseif "
     "empty enddeclare endfor endforeach endif endswitch endwhile extends final finally fn for foreach function global goto "
     "if implements include include_once instanceof insteadof interface isset list match namespace new or print private "
     "protected public readonly require require_once return static switch throw trait try unset use var while xor yield",
     "int float bool string void mixed object iterable", "true false null TRUE FALSE NULL", "// #", "/* */", "\"'", '\\',
     true, false, false, '$', false, false, true, false, false, true, ""},
    {"swift",
     "associatedtype class deinit enum extension fileprivate func import init inout internal let open operator private "
     "protocol public rethrows static struct subscript typealias var break case continue default defer do else fallthrough "
     "for guard if in repeat return switch where while as catch is throw throws try async await some any",
     "Int Double Float Bool String Character Array Dictionary Set Optional Void", "true false nil self Self", "//", "/* */",
     "\"", '\\', false, false, false, 0, true, false, false, false, false, true, ""},
    {"dockerfile docker containerfile",
     "from run cmd label maintainer expose env add copy entrypoint volume user workdir arg onbuild stopsignal healthcheck "
     "shell as",
     "", "", "#", "", "\"'", '\\', true, true, false, '$', false, false, true, false, false, false, ""},
    {"makefile make mk", "ifeq ifneq ifdef ifndef else endif include define endef export override", "", "", "#", "", "\"'",
     '\\', false, true, false, '$', false, false, false, false, false, false, ""},
    {"hcl tf terraform tfvars",
     "resource variable output provider module data locals terraform backend required_providers for in if dynamic "
     "content each count depends_on lifecycle",
     "string number bool list map set object any", "true false null", "# //", "/* */", "\"", '\\', false, false, false, 0,
     false, false, true, false, false, false, ""},
};

struct Compiled {
    const Lang* lang;
    std::unordered_set<std::string> keywords, types, literals;
    std::vector<std::string> lineComments;
    std::vector<std::pair<std::string, std::string>> blockComments;
};

std::vector<std::string> Words(const char* text) {
    std::vector<std::string> out;
    std::string w;
    for (const char* p = text;; ++p) {
        if (*p == ' ' || *p == '\0') {
            if (!w.empty()) out.push_back(w);
            w.clear();
            if (!*p) break;
        } else {
            w += *p;
        }
    }
    return out;
}

const std::vector<Compiled>& AllCompiled() {
    static const std::vector<Compiled> all = [] {
        std::vector<Compiled> v;
        for (const Lang& l : kLangs) {
            Compiled c;
            c.lang = &l;
            for (std::string w : Words(l.keywords)) c.keywords.insert(l.caseInsensitive ? LowerString(w) : w);
            for (std::string w : Words(l.types)) c.types.insert(l.caseInsensitive ? LowerString(w) : w);
            for (std::string w : Words(l.literals)) c.literals.insert(l.caseInsensitive ? LowerString(w) : w);
            c.lineComments = Words(l.lineComments);
            const auto blocks = Words(l.blockComments);
            for (size_t k = 0; k + 1 < blocks.size(); k += 2) c.blockComments.emplace_back(blocks[k], blocks[k + 1]);
            v.push_back(std::move(c));
        }
        return v;
    }();
    return all;
}

const Compiled* Find(std::string_view language) {
    const std::string name = LowerString(language);
    for (const Compiled& c : AllCompiled())
        for (const std::string& n : Words(c.lang->names))
            if (n == name) return &c;
    return nullptr;
}

void General(const Compiled& c, std::string_view s, Out& out) {
    const Lang& L = *c.lang;
    size_t i = 0;
    bool lineStart = true;
    auto lookup = [&](std::string_view word) { return L.caseInsensitive ? LowerString(word) : std::string(word); };
    while (i < s.size()) {
        const char ch = s[i];
        if (ch == '\n') {
            lineStart = true;
            ++i;
            continue;
        }
        if (IsSpace(ch)) {
            ++i;
            continue;
        }
        const bool atLineStart = lineStart;
        lineStart = false;
        // Directives
        if (L.preprocessor && atLineStart && ch == '#') {
            size_t e = s.find('\n', i);
            if (e == npos) e = s.size();
            const size_t comment = s.substr(i, e - i).find("//");
            if (comment != npos) e = i + comment;
            out.Add(i, e, Token::Meta);
            i = e;
            continue;
        }
        // Comments
        bool done = false;
        for (const auto& [open, close] : c.blockComments) {
            if (StartsAt(s, i, open) && (open[0] != '=' || atLineStart)) {
                size_t e = s.find(close, i + open.size());
                e = e == npos ? s.size() : e + close.size();
                out.Add(i, e, Token::Comment);
                i = e;
                done = true;
                break;
            }
        }
        if (done) continue;
        for (const std::string& lc : c.lineComments) {
            if (!StartsAt(s, i, lc)) continue;
            if (lc == "#" && L.hashAtWordStart && i > 0 && !IsSpace(s[i - 1]) && s[i - 1] != '\n') continue;
            if (lc == "::" && !atLineStart) continue;
            size_t e = s.find('\n', i);
            if (e == npos) e = s.size();
            out.Add(i, e, Token::Comment);
            i = e;
            done = true;
            break;
        }
        if (done) continue;
        // Strings, with a prefix letter or two (r"...", f'...', @"...", $"...")
        size_t quoteAt = npos;
        if (std::strchr(L.quotes, ch)) {
            quoteAt = i;
        } else if (*L.stringPrefixes && std::strchr(L.stringPrefixes, ch) && (i == 0 || !IdChar(s[i - 1]))) {
            size_t p = i;
            while (p < s.size() && p - i < 3 && std::strchr(L.stringPrefixes, s[p])) ++p;
            if (p < s.size() && std::strchr(L.quotes, s[p])) quoteAt = p;
        }
        if (quoteAt != npos) {
            const char q = s[quoteAt];
            size_t e;
            if (L.tripleQuotes && StartsAt(s, quoteAt, std::string(3, q))) {
                e = s.find(std::string(3, q), quoteAt + 3);
                e = e == npos ? s.size() : e + 3;
            } else {
                const bool verbatim = quoteAt > i && (s[i] == '@' || s[i] == 'r' || s[i] == 'R');
                const char escape = verbatim || (q == '\'' && (L.hashAtWordStart || L.dashWords)) ? 0 : L.escape;
                e = StringEnd(s, quoteAt, q, escape, L.multilineStrings || q == '`' || verbatim);
            }
            out.Add(i, e, Token::String);
            i = e;
            continue;
        }
        // Numbers
        if (IsDigit(ch) || (ch == '.' && i + 1 < s.size() && IsDigit(s[i + 1]))) {
            const size_t e = NumberEnd(s, i);
            out.Add(i, e, Token::Number);
            i = e;
            continue;
        }
        // Variables
        if (L.variable && ch == L.variable && i + 1 < s.size()) {
            size_t e = i + 1;
            if (L.variable == '%') {
                // %name%, %%a, %1
                if (s[e] == '%') {
                    e += 1;
                    if (e < s.size() && IdChar(s[e])) ++e;
                } else {
                    const size_t close = s.find('%', e);
                    const size_t line = s.find('\n', e);
                    if (close != npos && (line == npos || close < line) && close > e) e = close + 1;
                    else if (IsDigit(s[e]) || s[e] == '~') e = std::min(s.size(), e + 1);
                }
            } else if (s[e] == '{') {
                const size_t close = s.find('}', e);
                const size_t line = s.find('\n', e);
                e = close != npos && (line == npos || close < line) ? close + 1 : e + 1;
            } else if (s[e] == '(' && L.variable == '$' && !L.dashWords) {
                e += 1;  // $( ... ): only the opening
            } else if (IdChar(s[e]) || (L.variable == '$' && std::strchr("@#?*!$-0123456789_", s[e]))) {
                if (IdChar(s[e])) {
                    while (e < s.size() && (IdChar(s[e]) || (L.dashWords && s[e] == ':' && e + 1 < s.size() && IdChar(s[e + 1])))) ++e;
                } else {
                    ++e;
                }
            } else if (L.variable == '@' && s[e] == '@') {
                ++e;
                while (e < s.size() && IdChar(s[e])) ++e;
            }
            if (e > i + 1) {
                const std::string word = lookup(s.substr(i, e - i));
                out.Add(i, e, c.literals.count(word) ? Token::Literal : Token::Variable);
                i = e;
                continue;
            }
        }
        // Decorators and annotations
        if (L.decorators && ch == '@' && i + 1 < s.size() && IdStart(s[i + 1])) {
            size_t e = i + 1;
            while (e < s.size() && (IdChar(s[e]) || s[e] == '.')) ++e;
            out.Add(i, e, Token::Meta);
            i = e;
            continue;
        }
        // Words
        const bool dashWord = L.dashWords && ch == '-' && i + 1 < s.size() && IsAlpha(s[i + 1]) && (i == 0 || !IdChar(s[i - 1]));
        if (IdStart(ch) || dashWord) {
            size_t e = i + 1;
            while (e < s.size() && (IdChar(s[e]) || (L.dashWords && s[e] == '-' && e + 1 < s.size() && IsAlpha(s[e + 1])))) ++e;
            if (L.caseInsensitive && e < s.size() && s[e] == '?') ++e;  // Ruby's defined?
            const std::string_view raw = s.substr(i, e - i);
            const std::string word = lookup(raw);
            Token t = Token::Plain;
            if (L.escape == 0 && L.variable == '%' && word == "rem" && atLineStart) {
                size_t end = s.find('\n', i);
                if (end == npos) end = s.size();
                out.Add(i, end, Token::Comment);
                i = end;
                continue;
            }
            if (dashWord) t = c.keywords.count(word) ? Token::Keyword : Token::Attribute;
            else if (c.keywords.count(word)) t = Token::Keyword;
            else if (c.literals.count(word)) t = Token::Literal;
            else if (c.types.count(word)) t = Token::Type;
            else if (L.dashWords && raw.find('-') != npos) t = Token::Function;  // Verb-Noun
            else if (L.macros && e < s.size() && s[e] == '!') {
                ++e;
                t = Token::Meta;
            } else {
                size_t p = e;
                while (p < s.size() && IsSpace(s[p])) ++p;
                if (p < s.size() && s[p] == '(') t = Token::Function;
                else if (L.capitalTypes && raw[0] >= 'A' && raw[0] <= 'Z' && raw.size() > 1 &&
                         std::any_of(raw.begin(), raw.end(), [](char x) { return x >= 'a' && x <= 'z'; }))
                    t = Token::Type;
            }
            out.Add(i, e, t);
            i = e;
            continue;
        }
        ++i;
    }
}

// --- Languages with their own shape

void Json(std::string_view s, Out& out) {
    size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '"') {
            const size_t e = StringEnd(s, i, '"', '\\', false);
            size_t p = e;
            while (p < s.size() && (IsSpace(s[p]) || s[p] == '\n')) ++p;
            out.Add(i, e, p < s.size() && s[p] == ':' ? Token::Key : Token::String);
            i = e;
        } else if (IsDigit(c) || (c == '-' && i + 1 < s.size() && IsDigit(s[i + 1]))) {
            const size_t e = NumberEnd(s, c == '-' ? i + 1 : i);
            out.Add(i, e, Token::Number);
            i = e;
        } else if (StartsAt(s, i, "//")) {
            size_t e = s.find('\n', i);
            if (e == npos) e = s.size();
            out.Add(i, e, Token::Comment);
            i = e;
        } else if (StartsAt(s, i, "/*")) {
            size_t e = s.find("*/", i + 2);
            e = e == npos ? s.size() : e + 2;
            out.Add(i, e, Token::Comment);
            i = e;
        } else if (IsAlpha(c)) {
            size_t e = i;
            while (e < s.size() && IdChar(s[e])) ++e;
            const std::string_view w = s.substr(i, e - i);
            if (w == "true" || w == "false" || w == "null") out.Add(i, e, Token::Literal);
            i = e;
        } else {
            ++i;
        }
    }
}

bool YamlLiteral(std::string_view v) {
    const std::string l = LowerString(v);
    return l == "true" || l == "false" || l == "null" || l == "~" || l == "yes" || l == "no" || l == "on" || l == "off";
}

bool YamlNumber(std::string_view v) {
    if (v.empty()) return false;
    size_t i = v[0] == '-' || v[0] == '+' ? 1 : 0;
    if (i >= v.size() || !(IsDigit(v[i]) || v[i] == '.')) return false;
    return NumberEnd(v, i) == v.size() || v == ".inf" || v == ".nan";
}

// A flow collection or the rest of a line after a key: strings, numbers, literals and a comment.
void YamlValue(std::string_view s, size_t i, size_t end, Out& out) {
    while (i < end) {
        const char c = s[i];
        if (IsSpace(c)) {
            ++i;
            continue;
        }
        if (c == '#' && (i == 0 || IsSpace(s[i - 1]))) {
            out.Add(i, end, Token::Comment);
            return;
        }
        if (c == '"' || c == '\'') {
            const size_t e = std::min(end, StringEnd(s, i, c, c == '"' ? '\\' : 0, false));
            out.Add(i, e, Token::String);
            i = e;
            continue;
        }
        if (c == '&' || c == '*') {
            size_t e = i + 1;
            while (e < end && !IsSpace(s[e]) && !std::strchr(",]}", s[e])) ++e;
            out.Add(i, e, Token::Variable);
            i = e;
            continue;
        }
        if (c == '!') {
            size_t e = i + 1;
            while (e < end && !IsSpace(s[e])) ++e;
            out.Add(i, e, Token::Meta);
            i = e;
            continue;
        }
        if (std::strchr("[]{},", c)) {
            ++i;
            continue;
        }
        // A plain scalar: to a comment, or in flow to , ] or }.
        size_t e = i;
        while (e < end && !(s[e] == '#' && IsSpace(s[e - 1])) && !std::strchr(",]}", s[e])) ++e;
        size_t b = e;
        while (b > i && IsSpace(s[b - 1])) --b;
        const std::string_view v = s.substr(i, b - i);
        // A key inside a flow mapping.
        const size_t colon = v.find(": ");
        if (colon != npos) {
            out.Add(i, i + colon, Token::Key);
            i += colon + 1;
            continue;
        }
        out.Add(i, b, YamlNumber(v) ? Token::Number : YamlLiteral(v) ? Token::Literal : Token::String);
        i = e;
    }
}

void Yaml(std::string_view s, Out& out) {
    size_t i = 0;
    int blockIndent = -1;  // a block scalar's lines are those indented more than this
    while (i < s.size()) {
        size_t lineEnd = s.find('\n', i);
        if (lineEnd == npos) lineEnd = s.size();
        size_t p = i;
        while (p < lineEnd && s[p] == ' ') ++p;
        const int indent = static_cast<int>(p - i);
        const bool blankLine = p >= lineEnd || s[p] == '\r';
        if (blockIndent >= 0) {
            if (blankLine || indent > blockIndent) {
                out.Add(p, lineEnd, Token::String);
                i = lineEnd + 1;
                continue;
            }
            blockIndent = -1;
        }
        if (StartsAt(s, i, "---") || StartsAt(s, i, "...")) {
            out.Add(i, i + 3, Token::Meta);
            YamlValue(s, i + 3, lineEnd, out);
            i = lineEnd + 1;
            continue;
        }
        if (p < lineEnd && s[p] == '%') {
            out.Add(p, lineEnd, Token::Meta);
            i = lineEnd + 1;
            continue;
        }
        if (p < lineEnd && s[p] == '#') {
            out.Add(p, lineEnd, Token::Comment);
            i = lineEnd + 1;
            continue;
        }
        int keyIndent = indent;
        while (p + 1 < lineEnd && (s[p] == '-' || s[p] == '?') && (s[p + 1] == ' ')) {
            p += 2;
            while (p < lineEnd && s[p] == ' ') ++p;
            keyIndent = static_cast<int>(p - i);
        }
        if (p < lineEnd && s[p] == '-' && p + 1 == lineEnd) ++p;
        // A key: a quoted string or plain text, then ':' and a space or the line's end.
        size_t valueStart = p;
        if (p < lineEnd && (s[p] == '"' || s[p] == '\'')) {
            const size_t e = std::min(lineEnd, StringEnd(s, p, s[p], s[p] == '"' ? '\\' : 0, false));
            size_t q = e;
            while (q < lineEnd && s[q] == ' ') ++q;
            if (q < lineEnd && s[q] == ':' && (q + 1 == lineEnd || IsSpace(s[q + 1]))) {
                out.Add(p, e, Token::Key);
                valueStart = q + 1;
            }
        } else if (p < lineEnd && !std::strchr("[{&*!|>#", s[p])) {
            for (size_t q = p; q < lineEnd; ++q) {
                if (s[q] == '#' && q > p && IsSpace(s[q - 1])) break;
                if (s[q] == ':' && (q + 1 == lineEnd || IsSpace(s[q + 1]))) {
                    out.Add(p, q, Token::Key);
                    valueStart = q + 1;
                    break;
                }
            }
        }
        // A block scalar: | or >, with its options.
        size_t v = valueStart;
        while (v < lineEnd && s[v] == ' ') ++v;
        if (v < lineEnd && (s[v] == '|' || s[v] == '>')) {
            size_t e = v + 1;
            while (e < lineEnd && (IsDigit(s[e]) || s[e] == '-' || s[e] == '+')) ++e;
            out.Add(v, e, Token::Meta);
            YamlValue(s, e, lineEnd, out);
            blockIndent = valueStart > p ? keyIndent : indent - 1;
            if (valueStart == p) blockIndent = keyIndent - 1;
            i = lineEnd + 1;
            continue;
        }
        YamlValue(s, valueStart, lineEnd, out);
        i = lineEnd + 1;
    }
}

void Diff(std::string_view s, Out& out) {
    size_t i = 0;
    while (i < s.size()) {
        size_t e = s.find('\n', i);
        if (e == npos) e = s.size();
        const std::string_view line = s.substr(i, e - i);
        if (line.rfind("+++", 0) == 0 || line.rfind("---", 0) == 0 || line.rfind("diff ", 0) == 0 ||
            line.rfind("index ", 0) == 0 || line.rfind("new file", 0) == 0 || line.rfind("deleted file", 0) == 0 ||
            line.rfind("similarity", 0) == 0 || line.rfind("rename ", 0) == 0 || line.rfind("Binary files", 0) == 0)
            out.Add(i, e, Token::Meta);
        else if (line.rfind("@@", 0) == 0) out.Add(i, e, Token::Heading);
        else if (!line.empty() && line[0] == '+') out.Add(i, e, Token::Added);
        else if (!line.empty() && line[0] == '-') out.Add(i, e, Token::Removed);
        else if (!line.empty() && line[0] == '!') out.Add(i, e, Token::Type);
        i = e + 1;
    }
}

void Xml(std::string_view s, Out& out) {
    size_t i = 0;
    while (i < s.size()) {
        if (StartsAt(s, i, "<!--")) {
            size_t e = s.find("-->", i + 4);
            e = e == npos ? s.size() : e + 3;
            out.Add(i, e, Token::Comment);
            i = e;
        } else if (StartsAt(s, i, "<![CDATA[")) {
            size_t e = s.find("]]>", i);
            e = e == npos ? s.size() : e + 3;
            out.Add(i, e, Token::String);
            i = e;
        } else if (StartsAt(s, i, "<!") || StartsAt(s, i, "<?")) {
            size_t e = s.find('>', i);
            e = e == npos ? s.size() : e + 1;
            out.Add(i, e, Token::Meta);
            i = e;
        } else if (s[i] == '<' && i + 1 < s.size() && (IsAlpha(s[i + 1]) || s[i + 1] == '/')) {
            size_t p = i + 1;
            if (s[p] == '/') ++p;
            const size_t name = p;
            while (p < s.size() && (IdChar(s[p]) || s[p] == ':' || s[p] == '-' || s[p] == '.')) ++p;
            out.Add(name, p, Token::Tag);
            while (p < s.size() && s[p] != '>') {
                if (s[p] == '"' || s[p] == '\'') {
                    const size_t e = StringEnd(s, p, s[p], 0, true);
                    out.Add(p, e, Token::String);
                    p = e;
                } else if (IdStart(s[p])) {
                    size_t e = p;
                    while (e < s.size() && (IdChar(s[e]) || s[e] == ':' || s[e] == '-' || s[e] == '.')) ++e;
                    out.Add(p, e, Token::Attribute);
                    p = e;
                } else if (s[p] == '<') {
                    break;
                } else {
                    ++p;
                }
            }
            i = p < s.size() && s[p] == '>' ? p + 1 : p;
        } else if (s[i] == '&') {
            size_t e = i + 1;
            while (e < s.size() && e - i < 32 && (IdChar(s[e]) || s[e] == '#')) ++e;
            if (e < s.size() && s[e] == ';') {
                out.Add(i, e + 1, Token::Literal);
                i = e + 1;
            } else {
                ++i;
            }
        } else {
            ++i;
        }
    }
}

// INI, TOML, .properties, .env: [sections], key = value, ; and # comments.
void Ini(std::string_view s, Out& out) {
    size_t i = 0;
    while (i < s.size()) {
        size_t e = s.find('\n', i);
        if (e == npos) e = s.size();
        size_t p = i;
        while (p < e && IsSpace(s[p])) ++p;
        if (p < e && (s[p] == ';' || s[p] == '#')) {
            out.Add(p, e, Token::Comment);
        } else if (p < e && s[p] == '[') {
            size_t close = s.find(']', p);
            if (close == npos || close > e) close = e - 1;
            out.Add(p, close + 1, Token::Heading);
        } else if (p < e) {
            size_t eq = p;
            while (eq < e && s[eq] != '=' && s[eq] != ':' && s[eq] != '"' && s[eq] != '\'') ++eq;
            if (eq < e && (s[eq] == '=' || s[eq] == ':')) {
                size_t k = eq;
                while (k > p && IsSpace(s[k - 1])) --k;
                out.Add(p, k, Token::Key);
                size_t v = eq + 1;
                while (v < e && IsSpace(s[v])) ++v;
                // The value: strings, numbers, literals, arrays; a comment after white space.
                while (v < e) {
                    const char c = s[v];
                    if (c == '"' || c == '\'') {
                        size_t end;
                        if (StartsAt(s, v, std::string(3, c))) {
                            end = s.find(std::string(3, c), v + 3);
                            end = end == npos ? s.size() : end + 3;
                        } else {
                            end = StringEnd(s, v, c, c == '"' ? '\\' : 0, false);
                        }
                        out.Add(v, end, Token::String);
                        v = end;
                        if (end > e) e = s.find('\n', end) == npos ? s.size() : s.find('\n', end);
                    } else if ((c == '#' || c == ';') && IsSpace(s[v - 1])) {
                        out.Add(v, e, Token::Comment);
                        v = e;
                    } else if (IsDigit(c) || ((c == '-' || c == '+') && v + 1 < e && IsDigit(s[v + 1]))) {
                        size_t end = NumberEnd(s, IsDigit(c) ? v : v + 1);
                        while (end < e && (IsDigit(s[end]) || std::strchr("-:TZ.+", s[end]))) ++end;  // dates
                        out.Add(v, end, Token::Number);
                        v = end;
                    } else if (IdStart(c)) {
                        size_t end = v;
                        while (end < e && IdChar(s[end])) ++end;
                        const std::string w = LowerString(s.substr(v, end - v));
                        if (w == "true" || w == "false" || w == "yes" || w == "no" || w == "on" || w == "off" || w == "null")
                            out.Add(v, end, Token::Literal);
                        v = end;
                    } else {
                        ++v;
                    }
                }
            }
        }
        i = e + 1;
    }
}

void Css(std::string_view s, Out& out) {
    size_t i = 0;
    int depth = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (StartsAt(s, i, "/*")) {
            size_t e = s.find("*/", i + 2);
            e = e == npos ? s.size() : e + 2;
            out.Add(i, e, Token::Comment);
            i = e;
        } else if (StartsAt(s, i, "//") && (i == 0 || s[i - 1] != ':')) {
            size_t e = s.find('\n', i);
            if (e == npos) e = s.size();
            out.Add(i, e, Token::Comment);
            i = e;
        } else if (c == '"' || c == '\'') {
            const size_t e = StringEnd(s, i, c, '\\', false);
            out.Add(i, e, Token::String);
            i = e;
        } else if (c == '{') {
            ++depth;
            ++i;
        } else if (c == '}') {
            if (depth > 0) --depth;
            ++i;
        } else if (c == '@' || (c == '$' && i + 1 < s.size() && IdStart(s[i + 1]))) {
            size_t e = i + 1;
            while (e < s.size() && (IdChar(s[e]) || s[e] == '-')) ++e;
            out.Add(i, e, c == '@' ? Token::Meta : Token::Variable);
            i = e;
        } else if (depth > 0 && c == '#' && i + 1 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1]))) {
            size_t e = i + 1;
            while (e < s.size() && std::isxdigit(static_cast<unsigned char>(s[e]))) ++e;
            out.Add(i, e, Token::Number);
            i = e;
        } else if (IsDigit(c) || (c == '.' && i + 1 < s.size() && IsDigit(s[i + 1]))) {
            size_t e = NumberEnd(s, i);
            if (e < s.size() && s[e] == '%') ++e;
            out.Add(i, e, Token::Number);
            i = e;
        } else if (IdStart(c) || c == '-' || ((c == '.' || c == '#' || c == ':') && depth == 0)) {
            size_t e = i + 1;
            while (e < s.size() && (IdChar(s[e]) || s[e] == '-')) ++e;
            size_t p = e;
            while (p < s.size() && IsSpace(s[p])) ++p;
            Token t = Token::Plain;
            if (depth > 0 && p < s.size() && s[p] == ':' && IdStart(c == '-' ? (i + 1 < s.size() ? s[i + 1] : ' ') : c)) t = Token::Key;
            else if (depth > 0 && p < s.size() && s[p] == '(') t = Token::Function;
            else if (depth == 0) t = c == '.' || c == '#' ? Token::Attribute : c == ':' ? Token::Keyword : Token::Tag;
            out.Add(i, e, t);
            i = e;
        } else {
            ++i;
        }
    }
}

void MarkdownCode(std::string_view s, Out& out) {
    size_t i = 0;
    bool fence = false;
    while (i < s.size()) {
        size_t e = s.find('\n', i);
        if (e == npos) e = s.size();
        size_t p = i;
        while (p < e && s[p] == ' ') ++p;
        if (StartsAt(s, p, "```") || StartsAt(s, p, "~~~")) {
            out.Add(p, e, Token::Meta);
            fence = !fence;
        } else if (fence) {
            out.Add(p, e, Token::String);
        } else if (p < e && s[p] == '#') {
            out.Add(p, e, Token::Heading);
        } else if (p < e && s[p] == '>') {
            out.Add(p, e, Token::Comment);
        } else {
            if (p + 1 < e && std::strchr("-*+", s[p]) && s[p + 1] == ' ') out.Add(p, p + 1, Token::Keyword);
            for (size_t q = p; q < e; ++q) {
                if (s[q] == '`') {
                    size_t close = s.find('`', q + 1);
                    if (close == npos || close > e) break;
                    out.Add(q, close + 1, Token::String);
                    q = close;
                }
            }
        }
        i = e + 1;
    }
}

void Delimited(std::string_view s, Out& out, char delimiter) {
    size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '"') {
            const size_t e = StringEnd(s, i, '"', 0, true);
            out.Add(i, e, Token::String);
            i = e;
            continue;
        }
        if (c == delimiter || c == '\n' || c == '\r') {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < s.size() && s[e] != delimiter && s[e] != '\n' && s[e] != '\r') ++e;
        size_t a = i, b = e;
        while (a < b && IsSpace(s[a])) ++a;
        while (b > a && IsSpace(s[b - 1])) --b;
        if (b > a && (IsDigit(s[a]) || ((s[a] == '-' || s[a] == '.') && a + 1 < b && IsDigit(s[a + 1]))) && NumberEnd(s, s[a] == '-' ? a + 1 : a) >= b)
            out.Add(a, b, Token::Number);
        i = e;
    }
}

enum class Special { None, Json, Yaml, Diff, Xml, Ini, Css, Markdown, Csv, Tsv };

Special SpecialOf(std::string_view language) {
    const std::string l = LowerString(language);
    auto in = [&](std::initializer_list<const char*> names) {
        return std::any_of(names.begin(), names.end(), [&](const char* n) { return l == n; });
    };
    if (in({"json", "jsonc", "json5", "jsonl", "ndjson", "geojson", "webmanifest", "jsonlines"})) return Special::Json;
    if (in({"yaml", "yml"})) return Special::Yaml;
    if (in({"diff", "patch", "udiff"})) return Special::Diff;
    if (in({"xml", "html", "htm", "xhtml", "svg", "xaml", "csproj", "vcxproj", "props", "targets", "plist", "rss", "atom",
            "xsl", "xslt", "vue", "nuspec", "resx"}))
        return Special::Xml;
    if (in({"ini", "cfg", "conf", "properties", "editorconfig", "gitconfig", "desktop", "env", "dotenv", "toml", "reg"}))
        return Special::Ini;
    if (in({"css", "scss", "less", "sass"})) return Special::Css;
    if (in({"markdown", "md", "mdx"})) return Special::Markdown;
    if (l == "csv") return Special::Csv;
    if (l == "tsv") return Special::Tsv;
    return Special::None;
}

}  // namespace

std::vector<Span> Highlight(std::string_view code, std::string_view language) {
    std::vector<Span> spans;
    if (code.size() > kMaxCode) return spans;
    Out out(spans);
    switch (SpecialOf(language)) {
        case Special::Json: Json(code, out); return spans;
        case Special::Yaml: Yaml(code, out); return spans;
        case Special::Diff: Diff(code, out); return spans;
        case Special::Xml: Xml(code, out); return spans;
        case Special::Ini: Ini(code, out); return spans;
        case Special::Css: Css(code, out); return spans;
        case Special::Markdown: MarkdownCode(code, out); return spans;
        case Special::Csv: Delimited(code, out, ','); return spans;
        case Special::Tsv: Delimited(code, out, '\t'); return spans;
        case Special::None: break;
    }
    if (const Compiled* c = Find(language)) General(*c, code, out);
    return spans;
}

bool Knows(std::string_view language) { return SpecialOf(language) != Special::None || Find(language) != nullptr; }

}  // namespace tn::inspect::hl
