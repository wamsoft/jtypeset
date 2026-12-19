/**
 * md2pdf — Markdown → PDF のコマンドライン（Python 版 jtypeset-md と同じ指定を受ける）
 *
 *     md2pdf report.md                    # report.pdf
 *     md2pdf report.md -o out.pdf --vertical --paper A5 --font fonts/mincho.otf
 *     md2pdf report.md --png 120          # 各ページの PNG も出す
 */
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <string>
#include <vector>

#include "md_convert.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

using typeset::md::Value;

namespace {

const char* kUsage =
    "usage: md2pdf [options] input.md|input.txt\n"
    "\n"
    "Markdown を typeset で組版して PDF にする（先頭に YAML front matter を書ける）\n"
    "\n"
    "  -o, --output PATH     出力 PDF（既定: 入力と同名 .pdf）\n"
    "  --paper NAME          A4 / A5 / B5 / B6 / 文庫 / 新書 / 148x210mm\n"
    "  --landscape           横向き\n"
    "  --vertical            縦組み\n"
    "  --columns N           段数\n"
    "  --font PATH           フォントファイル（複数可。最初が本文の第一候補）\n"
    "  --font-body KEY       本文の family（FontSet のキー）\n"
    "  --font-heading KEY    見出しの family\n"
    "  --size PT             本文サイズ（pt）\n"
    "  --toc                 先頭に目次\n"
    "  --no-numbering        見出しを採番しない\n"
    "  --no-indent           段落の一字下げをしない\n"
    "  --math HANDLER        数式ハンドラ: microtex / none / command:<コマンド>\n"
    "  --set KEY=VALUE       設定を 1 つ上書きする（front matter と同じキー。複数可）\n"
    "  --png DPI             各ページを PNG にも出す\n"
    "  --guides              版面の枠を描く（デバッグ）\n"
    "  --timings             段階ごとの時間を出す\n"
    "  -h, --help            この説明\n";

void err(const std::string& s) {
    std::fputs(s.c_str(), stderr);
    std::fputc('\n', stderr);
}

Value strList(const std::vector<std::string>& v) {
    Value l = Value::makeList();
    for (const std::string& s : v) l.list.push_back(Value::makeString(s));
    return l;
}

int run(const std::vector<std::string>& args) {
    std::string input, output;
    std::vector<std::string> fonts;
    Value ov = Value::makeMap();
    double png = 0.0;
    bool timings = false;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        auto need = [&](const char* name) -> std::string {
            if (i + 1 >= args.size()) throw std::runtime_error(std::string(name) + " needs a value");
            return args[++i];
        };
        if (a == "-h" || a == "--help") {
            std::fputs(kUsage, stdout);
            return 0;
        } else if (a == "-o" || a == "--output") {
            output = need("--output");
        } else if (a == "--paper") {
            ov.set("paper", Value::makeString(need("--paper")));
        } else if (a == "--landscape") {
            ov.set("landscape", Value::makeBool(true));
        } else if (a == "--vertical") {
            ov.set("writing", Value::makeString("vertical"));
        } else if (a == "--columns") {
            ov.set("columns", Value::makeNumber(std::atof(need("--columns").c_str())));
        } else if (a == "--font") {
            fonts.push_back(need("--font"));
        } else if (a == "--font-body") {
            ov.set("font_body", strList({need("--font-body")}));
        } else if (a == "--font-heading") {
            ov.set("font_heading", strList({need("--font-heading")}));
        } else if (a == "--size") {
            ov.set("size", Value::makeNumber(std::atof(need("--size").c_str())));
        } else if (a == "--toc") {
            ov.set("toc", Value::makeBool(true));
        } else if (a == "--no-numbering") {
            ov.set("numbering", Value::makeBool(false));
        } else if (a == "--no-indent") {
            ov.set("indent", Value::makeBool(false));
        } else if (a == "--math") {
            const std::string m = need("--math");
            Value mv = Value::makeMap();
            if (m.rfind("command:", 0) == 0) {
                mv.set("handler", Value::makeString("command"));
                mv.set("command", Value::makeString(m.substr(8)));
            } else {
                mv.set("handler", Value::makeString(m));
            }
            ov.set("math", mv);
        } else if (a == "--set") {
            const std::string kv = need("--set");
            const size_t eq = kv.find('=');
            if (eq == std::string::npos || eq == 0) throw std::runtime_error("--set needs KEY=VALUE: " + kv);
            ov.set(kv.substr(0, eq), typeset::md::parseYamlScalar(kv.substr(eq + 1)));
        } else if (a == "--png") {
            png = std::atof(need("--png").c_str());
        } else if (a == "--timings") {
            timings = true;
        } else if (a == "--guides") {
            ov.set("draw_guides", Value::makeBool(true));
        } else if (!a.empty() && a[0] == '-' && a != "-") {
            throw std::runtime_error("unknown option: " + a);
        } else if (input.empty()) {
            input = a;
        } else {
            throw std::runtime_error("too many inputs: " + a);
        }
    }
    if (input.empty()) {
        std::fputs(kUsage, stderr);
        return 2;
    }
    if (!fonts.empty()) {
        // 指定されたファイルをそのまま本文の候補にする（キー = パス）。--font-body / --font-heading があればそちらが勝つ
        ov.set("fonts", strList(fonts));
        auto withFallback = [&](std::vector<std::string> tail) {
            std::vector<std::string> v = fonts;
            v.insert(v.end(), tail.begin(), tail.end());
            return strList(v);
        };
        if (!ov.has("font_body")) ov.set("font_body", withFallback({"serif", "sans"}));
        if (!ov.has("font_heading")) ov.set("font_heading", withFallback({"sans", "serif"}));
        ov.set("font_mono", withFallback({"sans", "serif"}));
    }

    // .txt はテキストの記法（docs/text-notation.md）で、既定は縦組み
    {
        std::string ext = input.size() >= 4 ? input.substr(input.size() - 4) : std::string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext == ".txt" && !ov.has("format")) {
            ov.set("format", Value::makeString("text"));
            if (!ov.has("writing")) ov.set("writing", Value::makeString("vertical"));
        }
    }

    const typeset::md::ConvertResult res = typeset::md::convertFile(input, output, {}, png, ov);
    for (const std::string& w : res.warnings) err("md2pdf: warning: " + w);
    std::printf("%s: %d pages\n", res.output.c_str(), res.pages);
    if (timings)
        std::printf("convert %.3fs, layout %.3fs, pdf %.3fs, png %.3fs\n", res.convertSeconds, res.layoutSeconds,
                    res.pdfSeconds, res.pngSeconds);
    return res.ok ? 0 : 1;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, nullptr, 0, nullptr, nullptr);
        std::string s(n > 0 ? static_cast<size_t>(n - 1) : 0, '\0');
        if (n > 1) WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, s.data(), n, nullptr, nullptr);
        args.push_back(std::move(s));
    }
#else
int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
#endif
    try {
        return run(args);
    } catch (const std::exception& e) {
        err(std::string("md2pdf: ") + e.what());
        return 1;
    }
}
