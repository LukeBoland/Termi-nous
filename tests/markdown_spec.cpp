// The Markdown reader against the CommonMark specification's examples: markdown_spec <spec.json> [-v] [section].
// Also: markdown_spec --rtf <file> [dark|light] [width in twips] [language], which writes the Text view's RTF for a
// Markdown file (or, with a language, a code file) to stdout, for looking at in a rich edit control.
// spec.json is the specification's test file (https://spec.commonmark.org/0.31.2/spec.json); it isn't kept in this
// repository. With no file named, nothing is checked. Exits non-zero if an example fails.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "Markdown.h"
#include "Rtf.h"
#include "Structured.h"

using namespace tn::inspect;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("markdown_spec: no spec.json named, nothing checked\n");
        return 0;
    }
    if (std::string(argv[1]) == "--rtf" && argc > 2) {
        std::ifstream f(argv[2], std::ios::binary);
        std::stringstream text;
        text << f.rdbuf();
        const std::string theme = argc > 3 ? argv[3] : "dark";
        rtf::Style style = theme == "light" ? rtf::ThemeStyle("light", 0x1F2937, 0x6B7280, 0xFFFFFF)
                                            : rtf::ThemeStyle("dark", 0xD6DAE1, 0x8A93A3, 0x11141A);
        if (argc > 4) style.width = std::atoi(argv[4]);
        const std::string out = argc > 5 ? rtf::FromCode(text.str(), argv[5], style) : rtf::FromMarkdown(md::Parse(text.str()), style);
        std::fwrite(out.data(), 1, out.size(), stdout);
        return 0;
    }
    const bool verbose = argc > 2 && std::string(argv[2]) == "-v";
    const std::string only = argc > 3 ? argv[3] : "";
    std::ifstream in(argv[1], std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    Node spec;
    std::string error;
    if (!ParseJson(ss.str(), spec, &error)) {
        std::printf("can't read %s: %s\n", argv[1], error.c_str());
        return 2;
    }
    int passed = 0, failed = 0;
    for (const Node& example : spec.children) {
        std::string markdown, html, section;
        int number = 0;
        for (const Node& f : example.children) {
            if (f.key == "markdown") markdown = f.value;
            else if (f.key == "html") html = f.value;
            else if (f.key == "section") section = f.value;
            else if (f.key == "example") number = std::atoi(f.value.c_str());
        }
        if (!only.empty() && section != only) continue;
        if (markdown.empty() && html.empty()) {
            std::printf("example %d has no markdown or html\n", number);
            ++failed;
            continue;
        }
        md::Options options;
        options.gfm = false;
        const std::string got = md::ToHtml(md::Parse(markdown, options));
        if (got == html) {
            ++passed;
        } else {
            ++failed;
            std::printf("FAIL %d (%s)\n", number, section.c_str());
            if (verbose) std::printf("--- markdown\n%s--- expected\n%s--- got\n%s\n", markdown.c_str(), html.c_str(), got.c_str());
        }
    }
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
