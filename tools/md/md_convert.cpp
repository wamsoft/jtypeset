#include "md_convert.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <iterator>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <regex>
#include <stdexcept>
#include <type_traits>
#include <variant>

#include "md_highlight.hpp"
#include "md_tree.hpp"
#include "typeset/backend/pdf_writer.hpp"
#include "typeset/backend/raster.hpp"
#include "typeset/font/font_files.hpp"
#include "typeset/image/image.hpp"
#include "typeset/page/flow_layouter.hpp"
#include "typeset/notation/notation.hpp"
#include "typeset/text/encoding.hpp"
#include "typeset/text/hyphenation.hpp"
#include "typeset/text/utf.hpp"

#ifdef TYPESET_MD_HAS_MICROTEX
#include "microtex_handler.hpp"
#endif
#ifdef TYPESET_MD_HAS_MERMAID
#include "mermaid_handler.hpp"
#endif

namespace typeset::md {

namespace fs = std::filesystem;

// ------------------------------------------------------------------------------
// ファイル
// ------------------------------------------------------------------------------

namespace {


fs::path u8path(const std::string& s) {
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(s.begin(), s.end()));
#else
    return fs::u8path(s);
#endif
}

std::string pathString(const fs::path& p) {
#if defined(__cpp_char8_t)
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
#else
    return p.u8string();
#endif
}

} // namespace

bool readFileBytes(const std::string& path, std::string& out) {
    // フォルダは開かない（libstdc++ はフォルダを開けてしまい、読むと例外を投げる）
    std::error_code ec;
    if (path.empty() || fs::is_directory(u8path(path), ec)) return false;
    try {
        std::ifstream f(u8path(path), std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        return !f.bad();
    } catch (const std::exception&) {
        return false;
    }
}

bool writeFileBytes(const std::string& path, const std::string& bytes) {
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) return false;
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(f);
}

bool fileExists(const std::string& path) {
    std::error_code ec;
    return !path.empty() && fs::exists(u8path(path), ec);
}

// ------------------------------------------------------------------------------
// Options
// ------------------------------------------------------------------------------

namespace {

/// 真偽の設定は Python 版と同じく「値が真とみなせるか」で決める（空でない文字列は真。toc: TOC など）
bool truthy(const Value& v) {
    switch (v.type) {
    case Value::Type::Null: return false;
    case Value::Type::Bool: return v.boolean;
    case Value::Type::Number: return v.number != 0.0;
    case Value::Type::String: return !v.string.empty();
    case Value::Type::List: return !v.list.empty();
    case Value::Type::Map: return !v.map.empty();
    }
    return false;
}

} // namespace

std::vector<std::string> Options::update(const Value& map) {
    std::vector<std::string> warn;
    if (!map.isMap()) return warn;
    for (const auto& kv : map.map) {
        std::string key = kv.first;
        std::replace(key.begin(), key.end(), '-', '_');
        const Value& v = kv.second;
        auto str = [&](std::string& dst) { dst = v.asString(); };
        auto list = [&](std::vector<std::string>& dst) { dst = v.asStringList(); };
        if (key == "title") str(title);
        else if (key == "author") str(author);
        else if (key == "date") str(date);
        else if (key == "paper") str(paper);
        else if (key == "landscape") landscape = truthy(v);
        else if (key == "writing") str(writing);
        else if (key == "direction") str(direction);
        else if (key == "wrap") str(wrap);
        else if (key == "hyphenation") hyphenation = v;
        else if (key == "lang") str(lang);
        else if (key == "kinsoku") str(kinsoku);
        else if (key == "ruby_offset") rubyOffset = v.asNumber();
        else if (key == "columns") columns = static_cast<int>(v.asNumber(1));
        else if (key == "column_gap") columnGap = v.asNumber();
        else if (key == "margin") margin = v;
        else if (key == "fonts") {
            if (v.isList()) fonts = v;
            else { fonts = Value::makeList(); if (!v.isNull()) fonts.list.push_back(v); }
        }
        else if (key == "font_languages") fontLanguages = v;
        else if (key == "font_body") list(fontBody);
        else if (key == "font_heading") list(fontHeading);
        else if (key == "font_mono") list(fontMono);
        else if (key == "size") size = v.asNumber(size);
        else if (key == "line_height") lineHeight = v.asNumber(lineHeight);
        else if (key == "indent") indent = truthy(v);
        else if (key == "justify") justify = truthy(v);
        else if (key == "cjk_emphasis") cjkEmphasis = truthy(v);
        else if (key == "toc") toc = truthy(v);
        else if (key == "toc_depth") tocDepth = static_cast<int>(v.asNumber(2));
        else if (key == "numbering") numbering = truthy(v);
        else if (key == "heading_page_break") headingPageBreak = static_cast<int>(v.asNumber(0));
        else if (key == "header") { hasHeader = !v.isNull(); header = v.asString(); }
        else if (key == "footer") { hasFooter = !v.isNull(); footer = v.asString(); }
        else if (key == "links") str(links);
        else if (key == "link_color") str(linkColor);
        else if (key == "math") math = v.isMap() ? v : Value::makeMap();
        else if (key == "mermaid") mermaid = v.isMap() ? v : Value::makeMap();
        else if (key == "figure_format") str(figureFormat);
        else if (key == "table_format") str(tableFormat);
        else if (key == "equation_format") str(equationFormat);
        else if (key == "footnote_marker_format") str(footnoteMarkerFormat);
        else if (key == "footnote_label_format") str(footnoteLabelFormat);
        else if (key == "footnote_per_page") footnotePerPage = truthy(v);
        else if (key == "title_page") titlePage = truthy(v);
        else if (key == "highlight") highlight = truthy(v);
        else if (key == "highlight_style") str(highlightStyle);
        else if (key == "tab_width") tabWidth = static_cast<int>(v.asNumber(4));
        else if (key == "balance_last_page") balanceLastPage = truthy(v);
        else if (key == "draw_guides") drawGuides = truthy(v);
        else if (key == "format") str(format);
        else if (key == "encoding") str(encoding);
        else if (key == "tcy_digits") tcyDigits = static_cast<int>(v.asNumber(2));
        else if (key == "latin_language") str(latinLanguage);
        else if (key == "vertical_quotes") verticalQuotes = truthy(v);
        else if (key == "upright_capitals") uprightCapitals = static_cast<int>(v.asNumber(0));
        else warn.push_back("unknown option '" + kv.first + "' (ignored)");
    }
    return warn;
}

// ------------------------------------------------------------------------------
// 補助
// ------------------------------------------------------------------------------

namespace {

std::u16string u16(const std::string& s) { return text::utf8ToUtf16(s); }

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    const char* ws = " \t\r\n";
    const size_t a = s.find_first_not_of(ws);
    if (a == std::string::npos) return std::string();
    const size_t b = s.find_last_not_of(ws);
    return s.substr(a, b - a + 1);
}

std::string rstripNewlines(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

/// 末尾の {#label} を切り出す
bool splitLabel(const std::string& text, std::string& rest, std::string& label) {
    static const std::regex re(R"(\s*\{#([A-Za-z0-9_:\-.]+)\}\s*$)");
    std::smatch m;
    if (!std::regex_search(text, m, re)) {
        rest = text;
        label.clear();
        return false;
    }
    rest = trim(text.substr(0, static_cast<size_t>(m.position(0))));
    // Python 版は rstrip だけ（先頭の空白は残す）
    rest = text.substr(0, static_cast<size_t>(m.position(0)));
    while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t' || rest.back() == '\n')) rest.pop_back();
    label = m[1].str();
    return true;
}

const std::map<std::string, Size>& papers() {
    static const std::map<std::string, Size> m = {
        {"A4", page::paper::A4}, {"A5", page::paper::A5}, {"B5", page::paper::B5}, {"B6", page::paper::B6},
        {"BUNKO", page::paper::Bunko}, {"文庫", page::paper::Bunko},
        {"SHINSHO", page::paper::Shinsho}, {"新書", page::paper::Shinsho},
    };
    return m;
}

bool parsePaper(const std::string& spec, bool landscape, Size& out) {
    const std::string t = trim(spec);
    auto it = papers().find(upper(t));
    if (it == papers().end()) it = papers().find(t);
    if (it != papers().end()) {
        out = it->second;
    } else {
        static const std::regex re(R"(^\s*([\d.]+)\s*(?:x|×)\s*([\d.]+)\s*(mm|pt|in)?\s*$)");
        std::smatch m;
        if (!std::regex_match(spec, m, re)) return false;
        const std::string unit = m[3].str();
        const float k = unit == "pt" ? 1.0f : unit == "in" ? kInch : kMm;
        out = Size{std::stof(m[1].str()) * k, std::stof(m[2].str()) * k};
    }
    if (landscape) out = page::paper::landscape(out);
    return true;
}

page::Margins parseMargins(const Value& spec, double defaultMm) {
    page::Margins m;
    const float d = static_cast<float>(defaultMm) * kMm;
    if (spec.isNull()) return page::Margins{d, d, d, d};
    if (spec.isNumber() || spec.isString()) {
        const float v = static_cast<float>(spec.asNumber(defaultMm)) * kMm;
        return page::Margins{v, v, v, v};
    }
    auto g = [&](const char* k) {
        const Value* v = spec.get(k);
        return static_cast<float>(v ? v->asNumber(defaultMm) : defaultMm) * kMm;
    };
    m.top = g("top");
    m.bottom = g("bottom");
    m.inner = g("inner");
    m.outer = g("outer");
    return m;
}

const std::vector<std::string>& defaultFontCandidates(const std::string& key) {
    static const std::map<std::string, std::vector<std::string>> m = {
        {"serif",
         {"data/NotoSerifJP-Regular.otf", "C:/Windows/Fonts/yumin.ttf", "C:/Windows/Fonts/msmincho.ttc",
          "/System/Library/Fonts/ヒラギノ明朝 ProN.ttc", "/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc",
          "/usr/share/fonts/noto-cjk/NotoSerifCJK-Regular.ttc"}},
        {"emoji",
         {"data/Noto-COLRv1.ttf", "data/NotoColorEmoji.ttf", "C:/Windows/Fonts/seguiemj.ttf",
          "/System/Library/Fonts/Apple Color Emoji.ttc", "/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf",
          "/usr/share/fonts/noto-color-emoji/NotoColorEmoji.ttf",
          "/usr/share/fonts/google-noto-emoji/NotoColorEmoji.ttf"}},
        {"sans",
         {"data/NotoSansJP-Regular.otf", "C:/Windows/Fonts/YuGothM.ttc", "C:/Windows/Fonts/meiryo.ttc",
          "C:/Windows/Fonts/msgothic.ttc", "/System/Library/Fonts/ヒラギノ角ゴシック W4.ttc",
          "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
          "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc"}},
    };
    static const std::vector<std::string> none;
    auto it = m.find(key);
    return it == m.end() ? none : it->second;
}

const std::vector<std::string>& defaultBoldCandidates(const std::string& key) {
    static const std::map<std::string, std::vector<std::string>> m = {
        {"serif",
         {"data/NotoSerifJP-Bold.otf", "C:/Windows/Fonts/yumindb.ttf",
          "/usr/share/fonts/opentype/noto/NotoSerifCJK-Bold.ttc", "/usr/share/fonts/noto-cjk/NotoSerifCJK-Bold.ttc"}},
        {"sans",
         {"data/NotoSansJP-Bold.otf", "C:/Windows/Fonts/YuGothB.ttc",
          "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc", "/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc"}},
    };
    static const std::vector<std::string> none;
    auto it = m.find(key);
    return it == m.end() ? none : it->second;
}

bool isAbsolute(const std::string& p) { return u8path(p).is_absolute(); }


std::string joinPath(const std::string& base, const std::string& p) {
    return pathString(u8path(base) / u8path(p));
}

/// 既定のフォントの候補を探す。data/ の候補は 環境変数 JTYPESET_FONT_PATH → 実行ファイルの隣の設定ファイルの "fonts"
/// → 文書のフォルダ → 今のフォルダ → 共有フォントフォルダの順
std::string findDefaultFontIn(const std::string& baseDir, const std::string& cand,
                              const std::function<bool(const std::string&)>& fileOk) {
    if (isAbsolute(cand)) return fileOk(cand) ? cand : std::string();
    if (cand.rfind("data/", 0) == 0) {
        static const std::vector<std::string> appDirs = font::appFontDirs();
        for (const std::string& dir : appDirs) {
            const std::string p = joinPath(dir, cand.substr(5));
            if (fileOk(p)) return p;
        }
    }
    const std::string inBase = joinPath(baseDir, cand);
    if (fileOk(inBase)) return inBase;
    if (fileOk(cand)) return cand;
    if (cand.rfind("data/", 0) == 0) {
        for (const std::string& dir : font::sharedFontDirs()) {
            const std::string p = joinPath(dir, cand.substr(5));
            if (fileOk(p)) return p;
        }
    }
    return std::string();
}


// ---- ルビ（Python 版 RUBY_RE と同じ。UTF-16 の上で探す）----
// ｜《 のエスケープ・《《傍点》》・｜親文字《ルビ》・漢字《ルビ》の規則はテキストの記法（notation、docs/text-notation.md）と同じ。
// {親文字|ルビ} は Markdown だけの書き方

constexpr size_t kRubyMaxBase = 20, kRubyMaxText = 50, kMaxEmphasis = 100;

struct RubyMatch {
    enum Kind { Ruby, Escape, Emphasis } kind = Ruby;
    size_t start = 0, end = 0;      ///< 記法全体
    std::u16string base, ruby;      ///< Escape は base に出す字、Emphasis は base に傍点を付ける字
};

/// i の UTF-16 位置の字（サロゲートペアは 1 字）と、その長さ
char32_t charAt(const std::u16string& t, size_t i, size_t& len) {
    len = 1;
    const char16_t c = t[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < t.size() && t[i + 1] >= 0xDC00 && t[i + 1] <= 0xDFFF) {
        len = 2;
        return 0x10000 + ((static_cast<char32_t>(c) - 0xD800) << 10) + (t[i + 1] - 0xDC00);
    }
    return c;
}

/// t[open] の 《 に対する 》（ルビは 1〜50 字で、《 ｜ | を含まない）。無ければ npos
size_t rubyClose(const std::u16string& t, size_t open) {
    size_t chars = 0;
    for (size_t k = open + 1; k < t.size();) {
        if (t[k] == u'》') return k > open + 1 ? k : std::u16string::npos;
        if (t[k] == u'《' || t[k] == u'｜' || t[k] == u'|' || ++chars > kRubyMaxText) return std::u16string::npos;
        size_t len = 1;
        charAt(t, k, len);
        k += len;
    }
    return std::u16string::npos;
}

bool rubyAt(const std::u16string& t, size_t i, RubyMatch& m) {
    const size_t n = t.size();
    // 0) ｜《 は 《 をそのまま
    if ((t[i] == u'｜' || t[i] == u'|') && i + 1 < n && t[i + 1] == u'《') {
        m.kind = RubyMatch::Escape;
        m.start = i;
        m.end = i + 2;
        m.base = u"《";
        return true;
    }
    // 1) 《《傍点》》
    if (t[i] == u'《' && i + 1 < n && t[i + 1] == u'《') {
        size_t chars = 0;
        for (size_t k = i + 2; k + 1 < n && chars <= kMaxEmphasis; ++k, ++chars) {
            if (t[k] == u'》' && t[k + 1] == u'》') {
                if (k == i + 2) break;
                m.kind = RubyMatch::Emphasis;
                m.start = i;
                m.end = k + 2;
                m.base = t.substr(i + 2, k - i - 2);
                return true;
            }
            if (t[k] == u'《') break;
        }
    }
    // 2) ｜親文字《ルビ》（親文字は 1〜20 字）
    if (t[i] == u'｜' || t[i] == u'|') {
        size_t j = i + 1, chars = 0;
        while (j < n && t[j] != u'《' && t[j] != u'》' && t[j] != u'｜' && t[j] != u'|' && chars <= kRubyMaxBase) {
            size_t len = 1;
            charAt(t, j, len);
            j += len;
            ++chars;
        }
        if (j > i + 1 && chars <= kRubyMaxBase && j < n && t[j] == u'《') {
            const size_t k = rubyClose(t, j);
            if (k != std::u16string::npos) {
                m.kind = RubyMatch::Ruby;
                m.start = i;
                m.end = k + 1;
                m.base = t.substr(i + 1, j - i - 1);
                m.ruby = t.substr(j + 1, k - j - 1);
                return true;
            }
        }
    }
    // 3) 漢字《かんじ》（直前の漢字の続き。20 字を超えれば末尾の 20 字）
    {
        size_t len = 1;
        if (notation::isRubyKanji(charAt(t, i, len))) {
            std::vector<size_t> starts;
            size_t j = i;
            while (j < n) {
                size_t l2 = 1;
                if (!notation::isRubyKanji(charAt(t, j, l2))) break;
                starts.push_back(j);
                j += l2;
            }
            if (j < n && t[j] == u'《' && starts.size() <= kRubyMaxBase) {
                const size_t k = rubyClose(t, j);
                if (k != std::u16string::npos) {
                    m.kind = RubyMatch::Ruby;
                    m.start = i;
                    m.end = k + 1;
                    m.base = t.substr(i, j - i);
                    m.ruby = t.substr(j + 1, k - j - 1);
                    return true;
                }
            }
        }
    }
    // 3) {親文字|ルビ}（{index:} {ref:} {page:} は除く）
    if (t[i] == u'{') {
        const std::u16string rest = t.substr(i + 1, 6);
        if (rest.rfind(u"index:", 0) == 0 || rest.rfind(u"ref:", 0) == 0 || rest.rfind(u"page:", 0) == 0)
            return false;
        size_t j = i + 1;
        while (j < n && t[j] != u'{' && t[j] != u'}' && t[j] != u'|') ++j;
        if (j > i + 1 && j < n && t[j] == u'|') {
            size_t k = j + 1;
            while (k < n && t[k] != u'{' && t[k] != u'}') ++k;
            if (k > j + 1 && k < n && t[k] == u'}') {
                m.start = i;
                m.end = k + 1;
                m.base = t.substr(i + 1, j - i - 1);
                m.ruby = t.substr(j + 1, k - j - 1);
                return true;
            }
        }
    }
    return false;
}

bool isAsciiNonSpace(char16_t c) { return c < 0x80 && !(c == ' ' || (c >= 0x09 && c <= 0x0D)); }

/// "#rrggbb" / "#rgb" → 色（読めなければ fallback）
Paint parseColor(const std::string& s, const Paint& fallback) {
    std::string h = s.size() > 1 && s[0] == '#' ? s.substr(1) : s;
    if (h.size() == 3) h = std::string{h[0], h[0], h[1], h[1], h[2], h[2]};
    if (h.size() != 6 || h.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return fallback;
    const unsigned long v = std::stoul(h, nullptr, 16);
    Paint p;
    p.color = Color::rgb(static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v));
    return p;
}

/// 見出しの文書内リンクの名前（GitHub と同じ: 小文字にし、記号を除き、空白を - に）
std::string headingSlug(const std::u16string& text) {
    std::u16string out;
    for (char16_t c : text) {
        if (c < 0x80) {
            if ((c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'-' || c == u'_') out += c;
            else if (c >= u'A' && c <= u'Z') out += static_cast<char16_t>(c - u'A' + u'a');
            else if (c == u' ') out += u'-';
        } else if (c == 0x3000) {
            out += u'-';   // 全角空白
        } else if ((c >= 0x3001 && c <= 0x303F) || (c >= 0xFF01 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) ||
                   (c >= 0xFF3B && c <= 0xFF40) || (c >= 0xFF5B && c <= 0xFF65) || c == 0xFFFC ||
                   (c >= 0x2010 && c <= 0x206F && c != 0x2010 && c != 0x2011)) {
            // 和文の約物・一般句読点は除く
        } else {
            out += c;
        }
    }
    return text::utf16ToUtf8(out);
}

/// ネットワークのパスか（UNC・\\?\UNC・//host）。ファイルシステムに触らずに字面で見る
bool isNetworkPath(const std::string& p) {
    if (p.size() < 2) return false;
    const bool sep0 = p[0] == '\\' || p[0] == '/', sep1 = p[1] == '\\' || p[1] == '/';
    if (sep0 && sep1) return true;
    // Windows のリンクの行き先の NT 形式（\??\UNC\host\share）
    if (p.size() >= 8 && p.compare(0, 4, "\\??\\") == 0) {
        std::string u = p.substr(4, 4);
        for (char& c : u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return u == "UNC\\";
    }
    return false;
}

/// パスの途中か末尾のシンボリックリンクがネットワークを指すか（字面の確認をリンクですり抜けさせない）。
/// 各部分を前から順に見て、リンクなら行き先を字面で確かめてから辿る。ネットワークの行き先には触れない
bool linksToNetwork(const std::string& path) {
    fs::path cur = u8path(path).lexically_normal();
    for (int hop = 0; hop < 32; ++hop) {
        fs::path prefix;
        bool relinked = false;
        for (auto it = cur.begin(); it != cur.end(); ++it) {
            prefix /= *it;
            std::error_code ec;
            if (!fs::is_symlink(fs::symlink_status(prefix, ec))) continue;
            const fs::path target = fs::read_symlink(prefix, ec);
            if (ec) return false;
            if (isNetworkPath(pathString(target))) return true;
            fs::path next = target.is_absolute() ? target : prefix.parent_path() / target;
            for (auto rest = std::next(it); rest != cur.end(); ++rest) next /= *rest;
            cur = next.lexically_normal();
            relinked = true;
            break;
        }
        if (!relinked) return false;
    }
    return true;   // リンクが多すぎる（循環）
}

} // namespace

// ------------------------------------------------------------------------------
// 変換本体
// ------------------------------------------------------------------------------

struct Converter::Impl {
    Options opts;
    Options initialOpts;   ///< 構築時の設定（convert のたびにここから front matter と overrides を当て直す）
    Value overrides;
    std::string baseDir;
    Safety safety;
    font::FontSet fonts;
    std::unique_ptr<obj::ObjectRegistry> registry;
    bool mermaid = false;
    std::vector<std::string> warnings;
    block::Flow flow;
    ParsedDocument doc;
    std::vector<SourceRange> sources;   ///< flow.blocks と同じ並びの行範囲
    std::unique_ptr<text::HyphenationDictionary> hyphenation;

    TextStyle body, mono, small;
    TextStyle headStyles[7];
    ParagraphStyle pstyle, plainPstyle, headPstyle;
    Direction direction = Direction::Auto;
    WrapMode wrap = WrapMode::Mixed;
    KinsokuLevel kinsoku = KinsokuLevel::Strict;
    int footnoteDepth = 0;
    /// 脚注を展開した回数（参照のたびに本文を組むので、同じ脚注を大量に参照したり脚注の中で脚注を参照したりすると
    /// 指数的に増える。文書全体で上限を設ける）
    int footnoteCount = 0;
    static constexpr int kMaxFootnotes = 10000;
    std::map<std::string, int> slugCount;   ///< 見出しの slug の重複（2 つ目から -1, -2 …）
    /// 読んだ・宣言したフォント（キー → パスと指定）。convert をもう一度呼んだとき、同じものは開き直さない
    std::map<std::string, std::string> fontSpecs;
    bool fontsChanged = false;   ///< 前の convert から差し替えたフォントがある（シェイピングのキャッシュを捨てる）
    std::optional<text::TextEncoding> sourceEncoding;   ///< format が text / plain のときに読んだ文字コード

    TextStyle textStyle(const std::vector<std::string>& family, double size) const {
        TextStyle s;
        s.font.family = family;
        s.size = static_cast<Pt>(size);
        return s;
    }

    // ---- ファイル（Safety の制限をここで掛ける）----

    /// 開いてよいパスか（存在・通常のファイル・大きさ）。ネットワークのパスは文書のフォルダの中だけ（文書自体が共有に
    /// あるとき）。存在を確かめる前に字面で弾くので、弾いたパスにはファイルシステムで触れない
    std::string findDefaultFont(const std::string& cand) const {
        return findDefaultFontIn(baseDir, cand, [this](const std::string& p) { return fileOk(p); });
    }

    bool fileOk(const std::string& path) const {
        if (path.empty()) return false;
        if (!safety.allowNetworkPaths && isNetworkPath(path)) {
            const fs::path base = u8path(baseDir).lexically_normal();
            const fs::path p = u8path(path).lexically_normal();
            const std::string b = pathString(base), q = pathString(p);
            if (!isNetworkPath(b) || q.compare(0, b.size(), b) != 0) return false;
        }
        if (!safety.allowNetworkPaths && linksToNetwork(path)) return false;
        std::error_code ec;
        const fs::path p = u8path(path);
        if (safety.maxFileBytes == 0 && safety.allowNetworkPaths) return fs::exists(p, ec) && !fs::is_directory(p, ec);   // 既定（制限なし）はフォルダ以外なら通す
        if (!fs::is_regular_file(p, ec)) return false;
        const auto n = fs::file_size(p, ec);
        return !ec && (safety.maxFileBytes == 0 || n <= safety.maxFileBytes);
    }

    /// baseDir からの相対、無ければそのまま（Python 版の os.path.join(base_dir, path) → 無ければ path）。Safety を通す
    std::string resolve(const std::string& p) const {
        std::string full = isAbsolute(p) ? p : joinPath(baseDir, p);
        if (!fileOk(full)) full = p;
        return full;
    }

    bool readFile(const std::string& path, std::string& out) const {
        return fileOk(path) && readFileBytes(path, out);
    }

    // ---- 準備 ----

    void setupFonts() {
        std::map<std::string, bool> loaded;
        for (const Value& fv : opts.fonts.list) {
            Value f = fv;
            if (!f.isMap()) {
                Value m = Value::makeMap();
                m.set("path", f);
                f = m;
            }
            auto getS = [&](const char* k) { const Value* v = f.get(k); return v ? v->asString() : std::string(); };
            const std::string path = getS("path");
            const std::string key = getS("key");
            const Value* iv = f.get("index");
            const int index = iv ? static_cast<int>(iv->asNumber(0)) : 0;
            const std::string full = resolve(path);
            const Value* famV = f.get("family");
            const Value* langV = f.get("languages");
            const Value* lazyV = f.get("lazy");
            const bool declared = f.has("family") || f.has("weight") || f.has("italic") || f.has("languages") ||
                                  (lazyV && lazyV->asBool());
            if (declared) {
                if (!fileOk(full)) {
                    warnings.push_back("font not found: " + path);
                    continue;
                }
                const std::string k = key.empty() ? full : key;
                if (reuseFont(k, fontSpec(full, index, f))) {
                    loaded[key.empty() ? path : key] = true;
                    continue;
                }
                font::FontDeclaration d;
                d.key = key.empty() ? full : key;
                d.path = full;
                d.faceIndex = index;
                if (famV) d.family = famV->asStringList();
                const Value* wv = f.get("weight");
                d.weight = wv ? static_cast<int>(wv->asNumber(0)) : 0;
                const Value* itv = f.get("italic");
                if (itv && !itv->isNull()) d.italic = itv->asBool();
                if (langV) d.languages = langV->asStringList();
                fonts.declare(std::move(d));
                loaded[key.empty() ? path : key] = true;
            } else if (reuseFont(key.empty() ? full : key, fontSpec(full, index, Value()))) {
                loaded[key.empty() ? path : key] = true;
            } else if (!loadFont(full, key, index)) {
                warnings.push_back("font not loaded: " + path);
            } else {
                loaded[key.empty() ? path : key] = true;
            }
        }
        if (opts.fontLanguages.isMap()) {
            for (const auto& kv : opts.fontLanguages.map) fonts.setLanguageFonts(kv.first, kv.second.asStringList());
        }
        // 既定のキー serif / sans が無ければ探す。絵文字フォントは見つかれば末尾のフォールバックに足す
        for (const char* key : {"serif", "sans", "emoji"}) {
            if (loaded.count(key)) continue;
            for (const std::string& cand : defaultFontCandidates(key)) {
                const std::string full = findDefaultFont(cand);
                if (!full.empty() && (reuseFont(key, fontSpec(full, 0, Value())) || loadFont(full, key, 0))) {
                    loaded[key] = true;
                    break;
                }
            }
        }
        // 太字の face（同じ family 名で weight 700 として宣言する。使うまで開かない）
        for (const char* key : {"serif", "sans"}) {
            if (!loaded.count(key) || loaded.count(std::string(key) + "-bold")) continue;
            for (const std::string& cand : defaultBoldCandidates(key)) {
                const std::string full = findDefaultFont(cand);
                if (!full.empty()) {
                    if (reuseFont(std::string(key) + "-bold", fontSpec(full, 0, Value(), "bold"))) break;
                    font::FontDeclaration d;
                    d.key = std::string(key) + "-bold";
                    d.path = full;
                    d.family = {key};
                    d.weight = 700;
                    fonts.declare(std::move(d));
                    break;
                }
            }
        }
        if (fonts.size() == 0)
            throw std::runtime_error("no font could be loaded: specify fonts in the front matter or --font");
        if (loaded.count("emoji")) {
            for (auto* fams : {&opts.fontBody, &opts.fontHeading, &opts.fontMono}) {
                if (std::find(fams->begin(), fams->end(), "emoji") == fams->end()) fams->push_back("emoji");
            }
        }
    }

    /// フォントを開く（バイト列を自分で読むので UTF-8 のパスが通る）
    bool loadFont(const std::string& path, const std::string& key, int index) {
        std::string bytes;
        if (!readFile(path, bytes)) return false;
        return static_cast<bool>(fonts.loadMemory(key.empty() ? path : key, bytes.data(), bytes.size(), index));
    }

    /// フォントの指定の要約（パス・番号・宣言の中身）。同じ要約なら同じ face になる
    static std::string fontSpec(const std::string& full, int index, const Value& f, const char* extra = "") {
        std::string s = full + '\n' + std::to_string(index) + '\n' + extra;
        if (f.isMap()) {
            for (const char* k : {"family", "weight", "italic", "languages", "lazy"}) {
                const Value* v = f.get(k);
                if (!v) continue;
                s += std::string("\n") + k + '=';
                if (v->isList()) {
                    for (const std::string& x : v->asStringList()) s += x + ',';
                } else {
                    s += v->asString();
                }
            }
        }
        return s;
    }

    /// キー key に前の convert で同じ指定のフォントを用意してあれば true（開き直さない）。違えば記録して false
    bool reuseFont(const std::string& key, const std::string& spec) {
        auto it = fontSpecs.find(key);
        if (it != fontSpecs.end() && it->second == spec && fonts.has(key)) return true;
        if (it != fontSpecs.end()) fontsChanged = true;
        fontSpecs[key] = spec;
        return false;
    }

    void tune(ParagraphStyle& ps) const {
        ps.direction = direction;
        if (wrap != WrapMode::Mixed || hyphenation) {
            ps.lineBreak.wrap = wrap;
            if (hyphenation) ps.lineBreak.hyphenation = hyphenation.get();
        }
        if (kinsoku != KinsokuLevel::Strict) ps.spacing.kinsoku = kinsoku;
    }

    void setupStyles() {
        const Options& o = opts;
        body = textStyle(o.fontBody, o.size);
        body.language = o.lang;
        mono = textStyle(o.fontMono, o.size * 0.9);
        small = textStyle(o.fontBody, o.size * 0.8);
        const double scales[7] = {1.0, 1.7, 1.35, 1.15, 1.05, 1.0, 1.0};
        for (int level = 1; level <= 6; ++level) {
            headStyles[level] = textStyle(o.fontHeading, o.size * scales[level]);
            headStyles[level].font.weight = 600;
        }
        const std::string dir = lower(o.direction);
        direction = dir == "ltr" ? Direction::Ltr : dir == "rtl" ? Direction::Rtl : Direction::Auto;
        // 欧文のハイフネーション（TeX のパターン）
        hyphenation.reset();
        if (!o.hyphenation.isNull() && !(o.hyphenation.isBool() && !o.hyphenation.boolean)) {
            Value spec = o.hyphenation;
            if (!spec.isMap()) {
                Value m = Value::makeMap();
                m.set("en", spec);
                spec = m;
            }
            hyphenation = std::make_unique<text::HyphenationDictionary>();
            for (const auto& kv : spec.map) {
                const std::string path = kv.second.asString();
                const std::string full = resolve(path);
                std::string bytes;
                size_t n = 0;
                if (readFile(full, bytes)) n = hyphenation->forLanguage(kv.first).addPatterns(bytes);
                if (n == 0) warnings.push_back("hyphenation patterns not loaded: " + path);
            }
            if (hyphenation->empty()) hyphenation.reset();
        }
        const std::string w = lower(o.wrap);
        wrap = w == "char" ? WrapMode::Char : w == "word" ? WrapMode::Word : w == "none" ? WrapMode::None
                                                                                            : WrapMode::Mixed;
        const std::string k = lower(o.kinsoku);
        kinsoku = k == "normal" ? KinsokuLevel::Normal : k == "loose" ? KinsokuLevel::Loose : KinsokuLevel::Strict;

        pstyle = ParagraphStyle();
        pstyle.lineHeight = static_cast<float>(o.lineHeight);
        pstyle.firstLineIndent = o.indent ? 1.0f : 0.0f;
        tune(pstyle);
        if (!o.justify) pstyle.align = Align::Start;
        plainPstyle = ParagraphStyle();
        plainPstyle.lineHeight = static_cast<float>(o.lineHeight);
        plainPstyle.firstLineIndent = 0.0f;
        tune(plainPstyle);
        headPstyle = ParagraphStyle();
        tune(headPstyle);
        headPstyle.align = Align::Start;
        headPstyle.lineHeight = 1.4f;
        headPstyle.firstLineIndent = 0.0f;
    }

    void setupMath() {
        const Value& m = opts.math;
        const Value* hv = m.get("handler");
        std::string handler = lower(hv ? hv->asString() : "auto");
        if (handler == "auto") {
#ifdef TYPESET_MD_HAS_MICROTEX
            handler = "microtex";
#else
            handler = "none";
#endif
        }
        if (handler == "none" || handler.empty()) return;
        registry = std::make_unique<obj::ObjectRegistry>();
        if (handler == "microtex") {
#ifdef TYPESET_MD_HAS_MICROTEX
            handlers::MicroTexOptions mo;
            const Value* rd = m.get("res_dir");
            if (rd) mo.resDir = rd->asString();
            if (!safety.allowNetworkPaths && !mo.resDir.empty() && (isNetworkPath(mo.resDir) || linksToNetwork(mo.resDir))) {
                warnings.push_back("math.res_dir on the network is ignored: " + mo.resDir);
                mo.resDir.clear();
            }
            mo.textFamily = opts.fontBody.empty() ? "serif" : opts.fontBody[0];
            mo.sansFamily = opts.fontHeading.empty() ? "sans" : opts.fontHeading[0];
            registry->add("tex", handlers::makeMicroTexHandler(fonts, mo));
#else
            warnings.push_back("this build has no MicroTeX handler");
            registry.reset();
#endif
        } else if (handler == "command") {
            if (!safety.allowCommands) {
                warnings.push_back("math.handler=command is disabled for this document");
                registry.reset();
                return;
            }
            const Value* cmd = m.get("command");
            if (!cmd || cmd->asString().empty()) {
                warnings.push_back("math.handler=command needs math.command");
                return;
            }
            const Value* wd = m.get("workdir");
            registry->addCommand("tex", cmd->asString(), wd ? wd->asString() : std::string());
        } else if (handler == "mathtext") {
            warnings.push_back("math handler 'mathtext' is only available in the Python version");
        } else {
            warnings.push_back("unknown math handler: " + handler);
        }
    }

    void setupMermaid() {
        const Value& m = opts.mermaid;
        const Value* hv = m.get("handler");
        const std::string handler = lower(hv ? hv->asString() : "auto");
        if (handler == "none" || handler.empty() || handler == "off" || handler == "false") return;
#ifdef TYPESET_MD_HAS_MERMAID
        std::vector<std::string> family;
        const Value* fv = m.get("font");
        if (fv && !fv->isNull()) family = fv->asStringList();
        if (family.empty()) family = opts.fontHeading;
        if (family.empty()) family = {"sans"};
        if (!registry) registry = std::make_unique<obj::ObjectRegistry>();
        handlers::MermaidOptions mo;
        mo.family = family;
        const Value* sv = m.get("font_scale");
        mo.fontScale = static_cast<float>(sv ? sv->asNumber(0.9) : 0.9);
        const Value* tv = m.get("theme");
        mo.theme = tv ? tv->asString() : "default";
        registry->add("mermaid", handlers::makeMermaidHandler(fonts, mo));
        mermaid = true;
#else
        if (handler != "auto") warnings.push_back("this build has no mermaid handler");
#endif
    }

    // ---- 文書 ----

    void convert(const std::string& text) {
        // もう一度呼ばれたときのために、前の結果と、設定に当てた front matter・overrides を戻す（フォントは残す）
        opts = initialOpts;
        warnings.clear();
        flow = block::Flow{};
        sources.clear();
        slugCount.clear();
        registry.reset();
        mermaid = false;
        footnoteCount = 0;
        footnoteDepth = 0;
        fontsChanged = false;
        sourceEncoding.reset();
        {
            // 入力の種類は overrides（アプリ・コマンドライン）で決める。テキストには front matter が無い
            Options peek = initialOpts;
            peek.update(overrides);
            const std::string fmt = lower(peek.format);
            if (fmt == "text" || fmt == "plain") {
                addWarnings(opts.update(overrides));
                convertText(text, fmt == "text");
                return;
            }
        }
        doc = parseMarkdown(text);
        if (doc.hasFrontMatter) {
            std::vector<std::string> errs;
            const Value data = parseYaml(doc.frontMatter, &errs);
            for (const std::string& e : errs) warnings.push_back(e);
            if (data.isMap()) addWarnings(opts.update(data));
        }
        addWarnings(opts.update(overrides));
        if (opts.cjkEmphasis) {
            closeCjkEmphasis(doc.root);
            for (auto& fn : doc.footnotes) closeCjkEmphasis(fn.second);
        }
        setupFonts();
        if (fontsChanged) shapeCache = std::make_shared<inl::ShapeCache>();
        setupStyles();
        setupMath();
        setupMermaid();

        titleBlock();
        if (opts.toc) addToc();
        sources.clear();
        blocks(doc.root.children);
        fillSourceGaps();
    }

    // ---- テキスト（format: text / plain。記法は docs/text-notation.md）----

    static std::optional<text::TextEncoding> encodingOption(const std::string& name) {
        return text::encodingFromName(name);   // auto・知らない名前は判定する
    }

    bool verticalWriting() const {
        return !opts.writing.empty() && std::tolower(static_cast<unsigned char>(opts.writing[0])) == 'v';
    }

    /// 青空文庫の .txt の先頭: 題名・著者名の後に「-------」で囲んだ「【テキスト中に現れる記号について】」がある。
    /// その範囲 [from, to)（題名から説明の閉じの線まで）と題名・著者名を返す。無ければ false
    static bool aozoraHeader(const std::vector<std::string>& lines, size_t& to, std::string& title, std::string& author) {
        auto dashed = [](const std::string& l) {
            size_t n = 0;
            for (char c : l) {
                if (c == '-') ++n;
                else if (c != ' ' && c != '\t') return false;
            }
            return n >= 10;
        };
        const size_t limit = std::min<size_t>(lines.size(), 40);
        size_t open = SIZE_MAX;
        for (size_t i = 0; i < limit; ++i)
            if (dashed(lines[i])) { open = i; break; }
        if (open == SIZE_MAX || open + 1 >= lines.size()) return false;
        bool notes = false;
        size_t close = SIZE_MAX;
        for (size_t i = open + 1; i < lines.size() && i < open + 200; ++i) {
            if (lines[i].find("【テキスト中に現れる記号について】") != std::string::npos) notes = true;
            if (dashed(lines[i])) { close = i; break; }
        }
        if (!notes || close == SIZE_MAX) return false;
        std::vector<std::string> head;
        for (size_t i = 0; i < open; ++i)
            if (!trim(lines[i]).empty()) head.push_back(trim(lines[i]));
        if (head.empty()) return false;
        title = head[0];
        author = head.size() >= 2 ? head.back() : std::string();   // 題名と著者名の間に副題・訳者があることもある
        to = close + 1;
        return true;
    }

    void convertText(const std::string& bytes, bool notationOn) {
        doc = parseMarkdown(std::string());
        const text::DecodedText dec = text::decodeText(bytes, encodingOption(opts.encoding));
        sourceEncoding = dec.encoding;
        if (dec.invalid)
            warnings.push_back(std::to_string(dec.invalid) + " bytes could not be read as " +
                               text::encodingName(dec.encoding));

        std::vector<std::string> lines;   // 改行は CR LF・LF・CR
        for (size_t i = 0; i <= dec.utf8.size();) {
            size_t j = dec.utf8.find_first_of("\r\n", i);
            if (j == std::string::npos) j = dec.utf8.size();
            lines.push_back(dec.utf8.substr(i, j - i));
            if (j == dec.utf8.size()) break;
            i = j + ((dec.utf8[j] == '\r' && j + 1 < dec.utf8.size() && dec.utf8[j + 1] == '\n') ? 2 : 1);
        }
        if (!lines.empty() && lines.back().empty()) lines.pop_back();   // 最後の改行

        size_t first = 0;
        if (notationOn) {
            std::string t, a;
            size_t to = 0;
            if (aozoraHeader(lines, to, t, a)) {
                if (opts.title.empty()) opts.title = t;
                if (opts.author.empty()) opts.author = a;
                first = to;
                while (first < lines.size() && trim(lines[first]).empty()) ++first;   // 説明の後の空行も
            }
            // 文書全体の言語: 空行を除く最初の行が ［＃言語 xx］ だけ
            for (size_t i = first; i < lines.size(); ++i) {
                if (trim(lines[i]).empty()) continue;
                if (const auto lang = notation::documentLanguage(lines[i])) {
                    opts.lang = *lang;
                    lines[i].clear();
                    first = i + 1;
                }
                break;
            }
        }

        setupFonts();
        if (fontsChanged) shapeCache = std::make_shared<inl::ShapeCache>();
        setupStyles();
        titleBlock();
        if (opts.toc) addToc();
        sources.assign(flow.blocks.size(), SourceRange{0, static_cast<int>(std::min(first, lines.size()))});

        const bool vertical = verticalWriting();
        ParagraphStyle ps = plainPstyle;   // 1 行 = 1 段落。一字下げは書いた全角空白のまま
        if (!opts.justify) ps.align = Align::Start;
        const Pt blankSize = static_cast<Pt>(opts.size * opts.lineHeight);

        notation::Options no;
        no.vertical = vertical;
        no.tcyDigits = std::clamp(opts.tcyDigits, 0, 4);
        no.aozora = true;
        notation::State st;
        block::BreakKind pendingBreak = block::BreakKind::Auto;
        auto add = [&](size_t line) {
            sources.resize(flow.blocks.size(), SourceRange{static_cast<int>(line), static_cast<int>(line + 1)});
        };
        for (size_t i = first; i < lines.size(); ++i) {
            const std::string& line = lines[i];
            if (!notationOn) {
                if (trim(line).empty()) {
                    flow.addSpacer(blankSize);
                } else {
                    inl::Paragraph p = inl::Paragraph::plain(u16(line), body, ps);
                    p.runs[0].literal = true;
                    flow.addParagraph(std::move(p));
                }
                add(i);
                continue;
            }
            const notation::Line l = notation::parseLine(line, st, no);
            if (l.pageBreakBefore) pendingBreak = block::BreakKind::Page;
            else if (l.columnBreakBefore && pendingBreak == block::BreakKind::Auto) pendingBreak = block::BreakKind::Column;
            if (l.role == notation::LineRole::Hidden) continue;
            if (l.role == notation::LineRole::Blank) {
                block::SpacerBlock sp;
                sp.size = blankSize;
                sp.block.breakBefore = pendingBreak;
                pendingBreak = block::BreakKind::Auto;
                flow.blocks.push_back(std::move(sp));
                add(i);
                continue;
            }
            const bool heading = l.role == notation::LineRole::Heading;
            TextStyle base = body;
            if (heading) {
                const double scale[4] = {1.0, 1.35, 1.15, 1.05};
                base = textStyle(opts.fontBody, opts.size * scale[std::clamp(l.headingLevel, 1, 3)]);
                base.font.weight = 700;
                base.language = body.language;
            }
            inl::Paragraph p = textParagraph(l, base, vertical);
            p.style = heading ? headPstyle : ps;
            if (heading) p.style.lineHeight = static_cast<float>(opts.lineHeight);
            p.style.firstLineIndent = l.indentEm;
            p.style.hangingIndent = l.wrapIndentEm;
            block::BlockStyle bs;
            bs.breakBefore = pendingBreak;
            pendingBreak = block::BreakKind::Auto;
            if (l.endAlignEm) {
                p.style.align = Align::End;
                bs.endIndent = static_cast<Pt>(*l.endAlignEm * base.size);
            }
            if (heading) {
                bs.keepWithNext = true;
                bs.spaceBefore = static_cast<Pt>(opts.size * 0.5);
                bs.spaceAfter = static_cast<Pt>(opts.size * 0.5);
                flow.addHeading(std::move(p), std::clamp(l.headingLevel, 1, 3), bs, false);
            } else {
                flow.addParagraph(std::move(p), bs);
            }
            add(i);
        }
        sources.resize(flow.blocks.size(), SourceRange{static_cast<int>(lines.size()), static_cast<int>(lines.size())});
    }

    /// 解いた行 → 段落（言語・太字・斜体・傍線・正立の略語で run を分ける）
    inl::Paragraph textParagraph(const notation::Line& l, const TextStyle& base, bool vertical) {
        inl::Paragraph p;
        std::u16string t = l.text;
        const std::vector<notation::LanguageSpan> langs = notation::languageRuns(l, opts.latinLanguage);
        if (vertical && opts.verticalQuotes) {
            // 縦書きの和文の “ ” は 〝 〟 で組む（多くのフォントで “ ” は横倒しになる）。長さが同じなので位置はずれない
            for (const auto& r : langs) {
                if (!r.language.empty() && r.language.compare(0, 2, "ja") != 0) continue;
                if (r.language.empty() && lower(body.language).compare(0, 2, "ja") != 0) continue;
                for (size_t i = r.start; i < r.end; ++i) {
                    if (t[i] == u'\u201C') t[i] = u'\u301D';
                    else if (t[i] == u'\u201D') t[i] = u'\u301F';
                }
            }
        }
        const auto upright = vertical ? notation::uprightAbbreviations(l, std::clamp(opts.uprightCapitals, 0, 6))
                                      : std::vector<std::pair<size_t, size_t>>{};
        std::vector<size_t> cuts{0, t.size()};
        for (const auto& r : langs) { cuts.push_back(r.start); cuts.push_back(r.end); }
        for (const auto& s : l.styles) { cuts.push_back(s.start); cuts.push_back(s.end); }
        for (const auto& u : upright) { cuts.push_back(u.first); cuts.push_back(u.second); }
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
        for (size_t k = 0; k + 1 < cuts.size(); ++k) {
            const size_t a = cuts[k], b = cuts[k + 1];
            if (a >= b || b > t.size()) continue;
            TextStyle st = base;
            for (const auto& r : langs)
                if (r.start <= a && b <= r.end && !r.language.empty()) st.language = r.language;
            for (const auto& s : l.styles) {
                if (!(s.start <= a && b <= s.end)) continue;
                if (s.style == notation::SpanStyle::Bold) st.font.weight = 700;
                else if (s.style == notation::SpanStyle::Italic) st.font.italic = true;
                else st.underline = TextDecoration{};
            }
            for (const auto& u : upright)
                if (u.first <= a && b <= u.second) st.orientation = TextOrientation::Upright;
            inl::InlineRun run{t.substr(a, b - a), st};
            run.literal = true;   // テキストの {…} は置換しない
            p.runs.push_back(std::move(run));
        }
        if (p.runs.empty()) p.runs.push_back(inl::InlineRun{std::u16string(), base});
        p.annotations = l.annotations;
        if (opts.rubyOffset != 0.0)
            for (auto& a : p.annotations)
                if (a.type == inl::AnnotationType::Ruby) a.offset = static_cast<float>(opts.rubyOffset);
        return p;
    }

    void addWarnings(const std::vector<std::string>& w) {
        for (const std::string& s : w) warnings.push_back(s);
    }

    void titleBlock() {
        const Options& o = opts;
        if (o.title.empty()) return;
        TextStyle st = textStyle(o.fontHeading, o.size * 2.2);
        st.font.weight = 600;
        ParagraphStyle center;
        center.align = Align::Center;
        center.firstLineIndent = 0.0f;
        center.lineHeight = 1.4f;
        block::BlockStyle bs;
        bs.spaceBefore = static_cast<Pt>(o.size * 3);
        bs.spaceAfter = static_cast<Pt>(o.size * 1.2);
        flow.addParagraph(inl::Paragraph::plain(u16(o.title), st, center), bs);
        std::string sub;
        for (const std::string* x : {&o.author, &o.date}) {
            if (x->empty()) continue;
            if (!sub.empty()) sub += " ";
            sub += *x;
        }
        if (!sub.empty()) {
            block::BlockStyle bs2;
            bs2.spaceAfter = static_cast<Pt>(o.size * 2);
            flow.addParagraph(inl::Paragraph::plain(u16(sub), textStyle(o.fontBody, o.size), center), bs2);
        }
        if (o.titlePage) flow.addPageBreak();
    }

    void addToc() {
        block::TocBlock toc;
        toc.style = textStyle(opts.fontBody, opts.size);
        toc.maxLevel = opts.tocDepth;
        toc.block.spaceAfter = static_cast<Pt>(opts.size);
        block::BlockStyle bs;
        bs.keepWithNext = true;
        bs.spaceBefore = static_cast<Pt>(opts.size);
        bs.spaceAfter = static_cast<Pt>(opts.size * 0.5);
        flow.addParagraph(inl::Paragraph::plain(u"目次", headStyles[2], headPstyle), bs);
        flow.addToc(std::move(toc));
    }

    void addIndex() {
        block::IndexBlock idx;
        idx.style = textStyle(opts.fontBody, opts.size * 0.9);
        idx.block.spaceAfter = static_cast<Pt>(opts.size);
        flow.addIndex(std::move(idx));
    }

    // ---- ブロック ----

    /// ここまでに足したブロックのうち範囲の無いものに n の範囲を付ける（内側で付けたものはそのまま）
    void markSource(size_t from, int begin, int end) {
        if (sources.size() < flow.blocks.size()) sources.resize(flow.blocks.size());
        if (begin < 0) return;
        for (size_t k = from; k < sources.size(); ++k)
            if (!sources[k].valid()) sources[k] = SourceRange{begin, end};
    }

    /// 範囲の無いブロックを前後の間にする
    void fillSourceGaps() {
        sources.resize(flow.blocks.size());
        const int total = doc.root.hasLines() ? doc.root.lineEnd : 0;
        int prevEnd = 0;
        for (size_t k = 0; k < sources.size(); ++k) {
            if (sources[k].valid()) {
                prevEnd = std::max(prevEnd, sources[k].end);
                continue;
            }
            int next = std::max(total, prevEnd);
            for (size_t m = k + 1; m < sources.size(); ++m)
                if (sources[m].valid()) {
                    next = sources[m].begin;
                    break;
                }
            sources[k] = SourceRange{prevEnd, std::max(prevEnd, next)};
        }
    }

    void blocks(const std::vector<Node>& nodes) {
        for (size_t i = 0; i < nodes.size(); ++i) {
            const Node& n = nodes[i];
            const size_t from = flow.blocks.size();
            markSource(from, -1, -1);
            const size_t at = i;
            blockNode(nodes, i);
            int b = n.lineBegin, e = n.lineEnd;
            for (size_t k = at + 1; k <= i; ++k) {   // キャプションに使った次の段落も含める
                if (nodes[k].hasLines()) {
                    b = b < 0 ? nodes[k].lineBegin : std::min(b, nodes[k].lineBegin);
                    e = std::max(e, nodes[k].lineEnd);
                }
            }
            markSource(from, b, e);
        }
    }

    /// nodes[i] を組む（次のノードも使ったら i を進める）
    void blockNode(const std::vector<Node>& nodes, size_t& i) {
        {
            const Node& n = nodes[i];
            switch (n.kind) {
            case NodeKind::Heading: heading(n); break;
            case NodeKind::Paragraph: paragraphBlock(n); break;
            case NodeKind::BulletList:
            case NodeKind::OrderedList: list(n, 0); break;
            case NodeKind::CodeBlock: codeBlock(n); break;
            case NodeKind::Table: {
                // 直後の段落が「表: 〜」ならキャプション
                const Node* next = i + 1 < nodes.size() ? &nodes[i + 1] : nullptr;
                if (table(n, next)) ++i;
                break;
            }
            case NodeKind::Blockquote: blockquote(n); break;
            case NodeKind::Rule: {
                block::BlockStyle bs;
                bs.spaceBefore = static_cast<Pt>(opts.size * 0.8);
                bs.spaceAfter = static_cast<Pt>(opts.size * 0.8);
                flow.addRule(0.5f, Color{0, 0, 0, 255}, bs);
                break;
            }
            case NodeKind::HtmlBlock: html(n.text); break;
            default: break;
            }
        }
    }

    void heading(const Node& n) {
        const int level = std::clamp(n.level, 1, 6);
        std::vector<Node> children = n.children;
        std::string label;
        if (!children.empty() && children.back().kind == NodeKind::Text) {
            std::string rest;
            if (splitLabel(children.back().text, rest, label)) children.back().text = rest;
        }
        inl::Paragraph p = inlineParagraph(children, headStyles[level], headPstyle);
        block::BlockStyle bs;
        bs.keepWithNext = true;
        bs.spaceBefore = static_cast<Pt>(opts.size * (level == 1 ? 1.6 : level == 2 ? 1.0 : 0.7));
        bs.spaceAfter = static_cast<Pt>(opts.size * (level == 1 ? 0.6 : 0.4));
        bs.label = label;
        // 文書内リンク [..](#slug) の行き先（GitHub と同じ作り方）
        if (std::string slug = headingSlug(p.text()); !slug.empty()) {
            const int n = slugCount[slug]++;
            bs.anchors.push_back(n == 0 ? slug : slug + "-" + std::to_string(n));
        }
        if (opts.headingPageBreak && level <= opts.headingPageBreak && !flow.blocks.empty())
            bs.breakBefore = block::BreakKind::Page;
        flow.addHeading(std::move(p), level, bs, opts.numbering && level <= 3);
    }

    static bool isWhitespaceText(const Node& c) {
        return c.kind == NodeKind::Text && trim(c.text).empty();
    }

    void paragraphBlock(const Node& n) {
        const std::string content = lower(trim(n.plainText()));
        if (n.children.size() == 1 && n.children[0].kind == NodeKind::Text) {
            if (content == "[toc]") { addToc(); return; }
            if (content == "[index]") { addIndex(); return; }
        }
        std::vector<const Node*> nonWs;
        for (const Node& c : n.children)
            if (!isWhitespaceText(c) && c.kind != NodeKind::SoftBreak) nonWs.push_back(&c);
        // 画像だけの段落 → 図
        if (nonWs.size() == 1 && nonWs[0]->kind == NodeKind::Image) {
            figure(*nonWs[0]);
            return;
        }
        // $$ … $$ だけの段落（と式番号のラベル）→ 別行立ての数式
        if (!nonWs.empty() && nonWs[0]->kind == NodeKind::MathDisplay) {
            std::string tail;
            for (size_t i = 1; i < nonWs.size(); ++i) {
                if (nonWs[i]->kind != NodeKind::Text) { tail = "x"; break; }
                tail += nonWs[i]->text;
            }
            static const std::regex labelRe(R"(^\s*\((\S+)\)\s*$)");
            std::smatch m;
            if (nonWs.size() == 1 || std::regex_match(tail, m, labelRe)) {
                mathBlock(nonWs[0]->text, nonWs.size() == 1 ? std::string() : m[1].str());
                return;
            }
        }
        inl::Paragraph p = inlineParagraph(n.children, body, pstyle);
        block::BlockStyle bs;
        bs.orphans = 2;
        bs.widows = 2;
        bs.spaceAfter = static_cast<Pt>(opts.size * 0.3);
        flow.addParagraph(std::move(p), bs);
    }

    /// 箇条書きの項目の本文: 先頭から続く段落と行内要素（段落は改行でつなぐ）。最初のブロック（入れ子の列・コード・
    /// 引用・表など）から後ろは本文に入れず、その添字を返す（項目の後ろに、本文の位置まで下げて置く）
    size_t listItemContent(const Node& item, std::vector<Node>& runs) {
        const auto& ch = item.children;
        size_t k = 0;
        auto continues = [&](size_t i) {   // i から本文が続くか
            return i < ch.size() && (ch[i].kind == NodeKind::Paragraph || ch[i].isInline());
        };
        while (k < ch.size()) {
            const Node& c = ch[k];
            if (c.kind == NodeKind::Paragraph) {
                runs.insert(runs.end(), c.children.begin(), c.children.end());
                ++k;
            } else if (c.isInline()) {
                // 詰めた箇条書き（tight）は段落を作らずに行内要素が直に並ぶ
                while (k < ch.size() && ch[k].isInline()) runs.push_back(ch[k++]);
            } else {
                break;
            }
            if (continues(k)) {
                Node br;
                br.kind = NodeKind::HardBreak;
                runs.push_back(br);
            }
        }
        return k;
    }

    void list(const Node& n, int depth) {
        const bool ordered = n.kind == NodeKind::OrderedList;
        block::ListBlock lb;
        lb.marker = ordered ? block::ListBlock::Marker::Numbered : block::ListBlock::Marker::Bullet;
        if (ordered) lb.startNumber = static_cast<int>(n.start);
        lb.labelStyle = body;   // 記号・番号は本文の書式（項目が太字で始まっても番号は太字にしない）
        if (depth > 0) {
            // 入れ子は記号を字下げする（ラベル欄は行頭から始まるので、全角空白で押す）
            std::u16string bullet;
            for (int i = 0; i < depth; ++i) bullet += u"　";
            bullet += depth == 1 ? u"◦" : u"▪";   // 同梱の Noto JP にある字（‣ は無い）
            lb.bullet = bullet;
        }
        lb.labelWidth = static_cast<Pt>(opts.size * (1.5 + 1.0 * depth));
        lb.itemGap = static_cast<Pt>(opts.size * 0.15);
        lb.block.spaceBefore = static_cast<Pt>(opts.size * (depth == 0 ? 0.3 : 0.1));
        lb.block.spaceAfter = static_cast<Pt>(opts.size * (depth == 0 ? 0.5 : 0.1));
        ParagraphStyle itemPstyle;
        itemPstyle.lineHeight = static_cast<float>(opts.lineHeight);
        itemPstyle.firstLineIndent = 0.0f;
        if (!opts.justify) itemPstyle.align = Align::Start;
        struct After {
            size_t afterItem;    // この番号の項目の後に置く
            const Node* item;
            size_t first;        // item.children のここから後ろ
        };
        std::vector<After> after;
        for (const Node& item : n.children) {
            if (item.kind != NodeKind::ListItem) continue;
            std::vector<Node> runs;
            const size_t first = listItemContent(item, runs);
            lb.items.push_back(inlineParagraph(runs, body, itemPstyle));
            if (first < item.children.size()) after.push_back(After{lb.items.size(), &item, first});
        }
        if (after.empty()) {
            flow.addList(std::move(lb));
            return;
        }
        // 項目の中のブロックは、その項目までを 1 ブロック、項目の中のブロック、残りを次のブロックと分けて置く。
        // 入れ子の列は記号の字下げで、ほかのブロックは項目の本文の位置（ラベル欄の後ろ）まで下げる
        const Pt bodyIndent = lb.labelWidth + lb.gap;
        size_t cursor = 0;
        for (const After& a : after) {
            block::ListBlock part = sliceList(lb, cursor, a.afterItem);
            if (!part.items.empty()) flow.addList(std::move(part));
            const auto& ch = a.item->children;
            for (size_t k = a.first; k < ch.size(); ++k) {
                if (ch[k].kind == NodeKind::BulletList || ch[k].kind == NodeKind::OrderedList) {
                    list(ch[k], depth + 1);
                    continue;
                }
                const size_t from = flow.blocks.size();
                const ParagraphStyle saved = pstyle;
                pstyle.firstLineIndent = 0.0f;   // 項目の続きの段落は字下げしない
                blockNode(ch, k);
                pstyle = saved;
                flow.indentFrom(from, bodyIndent);
            }
            cursor = a.afterItem;
        }
        block::ListBlock rest = sliceList(lb, cursor, lb.items.size());
        if (!rest.items.empty()) flow.addList(std::move(rest));
    }

    static block::ListBlock sliceList(const block::ListBlock& lb, size_t a, size_t b) {
        block::ListBlock part = lb;
        part.items.assign(lb.items.begin() + static_cast<std::ptrdiff_t>(std::min(a, lb.items.size())),
                          lb.items.begin() + static_cast<std::ptrdiff_t>(std::min(b, lb.items.size())));
        part.startNumber = lb.startNumber + static_cast<int>(std::min(a, lb.items.size()));   // 番号は続きから
        return part;
    }

    void codeBlock(const Node& n) {
        std::string lang = trim(n.info);
        if (const size_t sp = lang.find_first_of(" \t"); sp != std::string::npos) lang = lang.substr(0, sp);
        if (lang == "$$math") {
            // 前処理で fence にした $$ … $$（info の残りが式のラベル）
            std::string label = trim(trim(n.info).substr(6));
            mathBlock(n.text, label);
            return;
        }
        if (lang == "mermaid" && mermaidBlock(n.text)) return;
        code(n.text, lang);
    }

    void code(const std::string& content, const std::string& lang) {
        const std::string text = rstripNewlines(content);
        ParagraphStyle ps;
        ps.preserveSpaces = true;
        ps.align = Align::Start;
        ps.lineHeight = 1.45f;
        ps.firstLineIndent = 0.0f;
        ps.tabWidth = opts.tabWidth;
        inl::Paragraph p;
        p.style = ps;
        if (!highlight(p, text, lang)) {
            inl::InlineRun r;
            r.text = u16(text);
            r.style = mono;
            r.literal = true;   // コードブロックは {...} を置換しない
            p.runs.push_back(std::move(r));
        }
        block::BlockStyle bs;
        bs.background = Color{242, 242, 242, 255};
        bs.padding = static_cast<Pt>(opts.size * 0.6);
        bs.keepTogether = true;
        bs.spaceBefore = static_cast<Pt>(opts.size * 0.4);
        bs.spaceAfter = static_cast<Pt>(opts.size * 0.8);
        flow.addParagraph(std::move(p), bs);
    }

    /// fence の言語名に応じて色を付ける（Lexilla。opts.highlight が false・言語名が無い・知らない言語なら false を返し、
    /// 呼び出し側が単色で組む）。種類ごとの色は Pygments の default スタイルに合わせてある
    bool highlight(inl::Paragraph& p, const std::string& text, const std::string& lang) {
        if (!opts.highlight || lang.empty() || !highlightStyleSupported(opts.highlightStyle)) return false;
        std::vector<HighlightSpan> spans;
        if (!highlightCode(text, lang, spans)) return false;
        for (const HighlightSpan& sp : spans) {
            if (sp.end <= sp.begin) continue;
            const TokenAppearance a = tokenAppearance(sp.cls, opts.highlightStyle);
            inl::InlineRun r;
            r.text = u16(text.substr(sp.begin, sp.end - sp.begin));
            r.style = mono;
            if (a.hasColor) r.style.fill = a.color;
            if (a.bold) r.style.font.weight = 700;
            if (a.italic) r.style.fakeItalic = true;
            r.literal = true;
            p.runs.push_back(std::move(r));
        }
        return true;
    }

    /// 表のセルでは `\|` はコードの中でも `|`（GFM。md4c はコードの中の `\` を残す）
    static void unescapeCellPipes(std::vector<Node>& nodes) {
        for (Node& n : nodes) {
            if (n.kind == NodeKind::CodeSpan) {
                std::string& t = n.text;
                for (size_t p = t.find("\\|"); p != std::string::npos; p = t.find("\\|", p + 1)) t.erase(p, 1);
            }
            unescapeCellPipes(n.children);
        }
    }

    static Align cellAlign(int a) { return a == 2 ? Align::Center : a == 3 ? Align::End : Align::Start; }

    /// next が「表: 〜」の段落ならキャプションにして true
    bool table(const Node& n, const Node* next) {
        block::TableBlock tb;
        ParagraphStyle cellPstyle;
        cellPstyle.align = Align::Start;
        cellPstyle.firstLineIndent = 0.0f;
        cellPstyle.lineHeight = 1.4f;
        const TextStyle cellStyle = textStyle(opts.fontBody, opts.size * 0.9);
        std::vector<Align> aligns;
        for (const Node& sec : n.children) {
            const bool head = sec.kind == NodeKind::TableHead;
            for (const Node& tr : sec.children) {
                if (tr.kind != NodeKind::TableRow) continue;
                block::TableRow row;
                row.header = head;
                for (const Node& td : tr.children) {
                    if (td.kind != NodeKind::TableCell) continue;
                    const Align al = cellAlign(td.align);
                    if (head) aligns.push_back(al);
                    block::TableCell cell;
                    ParagraphStyle ps = cellPstyle;
                    ps.align = al;
                    std::vector<Node> children = td.children;
                    unescapeCellPipes(children);
                    cell.paras.push_back(inlineParagraph(children, cellStyle, ps));
                    row.cells.push_back(std::move(cell));
                }
                tb.rows.push_back(std::move(row));
            }
        }
        size_t ncol = 0;
        for (const auto& r : tb.rows) ncol = std::max(ncol, r.cells.size());
        for (size_t c = 0; c < ncol; ++c) {
            block::TableColumn tc;
            tc.align = c < aligns.size() ? aligns[c] : Align::Start;
            tb.columns.push_back(tc);
        }
        tb.block.spaceBefore = static_cast<Pt>(opts.size * 0.6);
        tb.block.spaceAfter = static_cast<Pt>(opts.size * 0.8);
        tb.align = Align::Center;
        tb.fullWidth = tb.columns.size() >= 3;   // 列が多ければ版面いっぱいに
        bool usedNext = false;
        if (next && next->kind == NodeKind::Paragraph) {
            const std::string content = trim(next->plainText());
            static const std::regex capRe(R"(^(表|Table)\s*[:：]\s*([\s\S]*)$)");
            std::smatch m;
            if (std::regex_match(content, m, capRe)) {
                std::string text, label;
                splitLabel(m[2].str(), text, label);
                ParagraphStyle cap;
                cap.align = Align::Center;
                cap.firstLineIndent = 0.0f;
                tb.caption = inl::Paragraph::plain(u"{table}　" + u16(text), small, cap);
                tb.block.label = label;
                usedNext = true;
            }
        }
        flow.addTable(std::move(tb));
        return usedNext;
    }

    /// 引用の中の段落（入れ子の箇条書きの中も）を順に集める
    void collectParagraphs(const Node& n, std::vector<std::vector<Node>>& out) {
        for (size_t k = 0; k < n.children.size(); ++k) {
            const Node& c = n.children[k];
            if (c.kind == NodeKind::Paragraph || c.kind == NodeKind::Heading) {
                out.push_back(c.children);
            } else if (c.isInline()) {
                std::vector<Node> group;
                while (k < n.children.size() && n.children[k].isInline()) group.push_back(n.children[k++]);
                --k;
                out.push_back(std::move(group));
            } else {
                collectParagraphs(c, out);
            }
        }
    }

    /// 引用: 中のブロック（段落・リスト・コード・表・入れ子の引用…）をそのまま組み、全体を下げて左に線を引く。
    /// 深い入れ子は kMaxQuoteIndent 段までしか下げない（行が無くならないように）
    static constexpr int kMaxQuoteIndent = 8;
    int quoteDepth_ = 0;
    void blockquote(const Node& n) {
        const size_t from = flow.blocks.size();
        const ParagraphStyle saved = pstyle;
        pstyle.firstLineIndent = 0.0f;   // 引用の中の段落は一字下げしない
        ++quoteDepth_;
        for (size_t k = 0; k < n.children.size(); ++k) {
            if (n.children[k].isInline()) {   // 段落を作らずに行内要素が直に並ぶとき
                Node para;
                para.kind = NodeKind::Paragraph;
                while (k < n.children.size() && n.children[k].isInline()) para.children.push_back(n.children[k++]);
                --k;
                paragraphBlock(para);
                continue;
            }
            blockNode(n.children, k);
        }
        --quoteDepth_;
        pstyle = saved;
        if (quoteDepth_ >= kMaxQuoteIndent) return;
        block::StartBar bar;
        bar.offset = static_cast<Pt>(opts.size * 0.1);
        bar.width = static_cast<Pt>(opts.size * 0.25);
        bar.color = Color{208, 215, 222, 255};
        flow.indentFrom(from, static_cast<Pt>(opts.size * 1.0), bar);
    }

    void html(const std::string& content) {
        const std::string c = lower(trim(content));
        if (c.find("pagebreak") != std::string::npos || c.find("newpage") != std::string::npos) {
            flow.addPageBreak();
        } else if (c.find("columnbreak") != std::string::npos) {
            flow.addColumnBreak();
        } else if (c.rfind("<!--", 0) == 0 && c.find("columns") != std::string::npos) {
            static const std::regex re(R"(columns\s*[:=]\s*(\d+))");
            std::smatch m;
            if (std::regex_search(c, m, re)) {
                block::SectionBlock s;
                s.columns = std::stoi(m[1].str());
                flow.add(s);
            }
        } else if (c.find("toc") != std::string::npos && c.rfind("<!--", 0) == 0) {
            addToc();
        }
    }

    bool mermaidBlock(const std::string& content) {
        if (!mermaid) return false;
#ifdef TYPESET_MD_HAS_MERMAID
        const std::string err = handlers::checkMermaid(u16(content));
        if (!err.empty()) {
            warnings.push_back("mermaid: " + err + " (shown as code)");
            return false;
        }
        block::ObjectBlock ob;
        ob.handler = "mermaid";
        ob.source = u16(content);
        ob.textStyle = body;
        ob.block.spaceBefore = static_cast<Pt>(opts.size * 0.6);
        ob.block.spaceAfter = static_cast<Pt>(opts.size * 0.8);
        ob.block.keepTogether = true;
        flow.addObject(std::move(ob));
        return true;
#else
        return false;
#endif
    }

    void mathBlock(const std::string& content, const std::string& label) {
        block::ObjectBlock ob;
        ob.handler = "tex";
        ob.source = u16(trim(content));
        ob.textStyle = body;
        ob.numbered = !label.empty();
        ob.block.spaceBefore = static_cast<Pt>(opts.size * 0.5);
        ob.block.spaceAfter = static_cast<Pt>(opts.size * 0.5);
        ob.block.label = label;
        flow.addObject(std::move(ob));
    }

    void figure(const Node& img) {
        const std::string src = img.href;
        const std::string alt = img.plainText();
        const std::string title = img.title;
        std::string captionText, label;
        splitLabel(title.empty() ? alt : title, captionText, label);
        if (label.empty()) {
            std::string alt2;
            splitLabel(alt, alt2, label);
            if (title.empty()) captionText = alt2;
        }
        auto image = loadImage(src);
        if (!image) {
            flow.addParagraph(inl::Paragraph::plain(u16("[image not found: " + src + "]"), small, plainPstyle));
            return;
        }
        block::ImageBlock blk;
        blk.image = image;
        blk.size = Size{0.0f, 0.0f};
        blk.placement = block::ImagePlacement::Block;
        blk.align = Align::Center;
        if (!captionText.empty()) {
            ParagraphStyle cap;
            cap.align = Align::Center;
            cap.firstLineIndent = 0.0f;
            blk.caption = inl::Paragraph::plain(u"{fig}　" + u16(captionText), small, cap);
        }
        blk.block.spaceBefore = static_cast<Pt>(opts.size * 0.6);
        blk.block.spaceAfter = static_cast<Pt>(opts.size * 0.8);
        blk.block.label = label;
        flow.addImage(std::move(blk));
    }

    std::shared_ptr<dl::Image> loadImage(const std::string& src) {
        const std::string path = resolve(src);
        if (!fileOk(path)) {
            warnings.push_back("image not found: " + src);
            return nullptr;
        }
        std::string bytes;
        std::shared_ptr<dl::Image> img;
        if (readFile(path, bytes)) {
            int w = 0, h = 0;
            if (safety.maxImagePixels != 0 && image::probeMemory(bytes.data(), bytes.size(), w, h) &&
                static_cast<uint64_t>(w) * static_cast<uint64_t>(h) > safety.maxImagePixels) {
                warnings.push_back("image too large: " + src + " (" + std::to_string(w) + "x" + std::to_string(h) + ")");
                return nullptr;
            }
            img = image::loadMemory(bytes.data(), bytes.size());
        }
        if (!img) warnings.push_back("image load failed: " + src);
        return img;
    }

    // ---- インライン ----

    struct InlineState {
        inl::Paragraph* p = nullptr;
        size_t pos = 0;             ///< 段落テキストでの位置（UTF-16）
        int bold = 0, italic = 0, code = 0, underline = 0, strike = 0;
        bool inLink = false;
        std::string href;
        std::u16string linkText;
        char16_t last = 0;          ///< 段落テキストの最後の文字
    };

    TextStyle curStyle(const InlineState& s, const TextStyle& base) const {
        TextStyle st = s.code ? mono : base;
        if (s.bold) st.font.weight = 700;        // 太字 face があればそれを、無ければフェイクボールド
        if (s.italic) st.font.italic = true;     // 斜体 face があればそれを、無ければフェイク斜体
        if (s.underline) st.underline = TextDecoration();
        if (s.strike) st.strikethrough = TextDecoration();
        if (s.inLink && !opts.linkColor.empty()) {
            st.fill = parseColor(opts.linkColor, st.fill);
            st.underline = TextDecoration();
            st.underline->color = st.fill;
        }
        return st;
    }

    void emit(InlineState& s, const TextStyle& base, const std::u16string& text) {
        if (text.empty()) return;
        inl::InlineRun r;
        r.text = text;
        r.style = curStyle(s, base);
        r.literal = s.code > 0;     // コードは {…} をそのまま出す
        if (s.inLink) r.link = s.href;
        s.p->runs.push_back(std::move(r));
        s.pos += text.size();
        s.last = text.back();
        if (s.inLink) s.linkText += text;
    }

    void addSpecialRun(InlineState& s, size_t len, char16_t last) {
        s.pos += len;
        s.last = last;
    }

    /// 本文のテキスト（ルビ記法と脚注の参照 [^id] を解く）
    void addText(InlineState& s, const TextStyle& base, const std::string& utf8) {
        if (utf8.empty()) return;
        const std::u16string t = u16(utf8);
        size_t pos = 0;
        size_t i = 0;
        while (i < t.size()) {
            // 脚注の参照（定義のある id だけ）
            if (t[i] == u'[' && i + 1 < t.size() && t[i + 1] == u'^') {
                const size_t close = t.find(u']', i + 2);
                if (close != std::u16string::npos && close > i + 2) {
                    const std::string id = text::utf16ToUtf8(t.substr(i + 2, close - i - 2));
                    auto it = doc.footnotes.find(id);
                    if (it != doc.footnotes.end() && id.find_first_of(" \t\n") == std::string::npos) {
                        addRuby(s, base, t.substr(pos, i - pos));
                        footnoteRef(s, base, it->second);
                        i = close + 1;
                        pos = i;
                        continue;
                    }
                }
            }
            ++i;
        }
        addRuby(s, base, t.substr(pos));
    }

    void addRuby(InlineState& s, const TextStyle& base, const std::u16string& t) {
        size_t pos = 0;
        size_t i = 0;
        while (i < t.size()) {
            RubyMatch m;
            if (rubyAt(t, i, m)) {
                if (m.start > pos) emit(s, base, t.substr(pos, m.start - pos));
                const size_t start = s.pos;
                emit(s, base, m.base);
                if (m.kind == RubyMatch::Ruby) {
                    inl::Annotation ann = inl::Annotation::ruby(start, s.pos, m.ruby);
                    if (opts.rubyOffset != 0.0) ann.offset = static_cast<float>(opts.rubyOffset);
                    s.p->annotations.push_back(std::move(ann));
                } else if (m.kind == RubyMatch::Emphasis) {
                    s.p->annotations.push_back(inl::Annotation::emphasis(start, s.pos));
                }
                pos = m.end;
                i = m.end;
                continue;
            }
            ++i;
        }
        if (pos < t.size()) emit(s, base, t.substr(pos));
    }

    void footnoteRef(InlineState& s, const TextStyle& base, const Node& def) {
        if (footnoteDepth > 4) return;   // 脚注の中の脚注が循環しても止める
        if (++footnoteCount > kMaxFootnotes) {
            if (footnoteCount == kMaxFootnotes + 1) warnings.push_back("too many footnote references (the rest are dropped)");
            return;
        }
        ++footnoteDepth;
        inl::Paragraph note = footnoteParagraph(def);
        --footnoteDepth;
        s.p->addFootnote(std::move(note), inl::superscriptStyle(base));
        addSpecialRun(s, 4, u'}');   // "{fn}"（番号に置き換わる）
    }

    inl::Paragraph footnoteParagraph(const Node& def) {
        std::vector<std::vector<Node>> paras;
        collectParagraphs(def, paras);
        std::vector<Node> children;
        for (size_t i = 0; i < paras.size(); ++i) {
            if (i) {
                Node br;
                br.kind = NodeKind::HardBreak;
                children.push_back(br);
            }
            children.insert(children.end(), paras[i].begin(), paras[i].end());
        }
        ParagraphStyle ps;
        ps.firstLineIndent = 0.0f;
        ps.lineHeight = 1.4f;
        ps.align = Align::Start;
        return inlineParagraph(children, small, ps);
    }

    void inlineNodes(InlineState& s, const TextStyle& base, const std::vector<Node>& nodes) {
        for (const Node& c : nodes) {
            switch (c.kind) {
            case NodeKind::Text: addText(s, base, c.text); break;
            case NodeKind::SoftBreak:
                // 和文の途中の改行はアキにしない。欧文同士なら空白
                if (s.last && isAsciiNonSpace(s.last)) emit(s, base, u" ");
                break;
            case NodeKind::HardBreak: emit(s, base, u"\n"); break;
            case NodeKind::Strong:
                ++s.bold;
                inlineNodes(s, base, c.children);
                --s.bold;
                break;
            case NodeKind::Emphasis:
                ++s.italic;
                inlineNodes(s, base, c.children);
                --s.italic;
                break;
            case NodeKind::Strike:
                ++s.strike;
                inlineNodes(s, base, c.children);
                s.strike = std::max(0, s.strike - 1);
                break;
            case NodeKind::Underline:
                ++s.underline;
                inlineNodes(s, base, c.children);
                s.underline = std::max(0, s.underline - 1);
                break;
            case NodeKind::CodeSpan:
                ++s.code;
                emit(s, base, u16(c.text));
                --s.code;
                break;
            case NodeKind::Link: link(s, base, c); break;
            case NodeKind::Image: {
                auto image = loadImage(c.href);
                if (image) {
                    s.p->addImage(image, Size{0.0f, base.size}, curStyle(s, base));
                    addSpecialRun(s, 1, u'\uFFFC');
                } else {
                    addText(s, base, c.plainText());
                }
                break;
            }
            case NodeKind::Math:
            case NodeKind::MathDisplay:
                s.p->addObject("tex", u16(trim(c.text)), {}, curStyle(s, base));
                addSpecialRun(s, 1, u'\uFFFC');
                break;
            case NodeKind::HtmlInline: htmlInline(s, base, c.text); break;
            default:
                // 未対応の入れ子はテキストだけ拾う
                for (const Node& cc : c.children)
                    if (cc.kind == NodeKind::Text) addText(s, base, cc.text);
                break;
            }
        }
    }

    void link(InlineState& s, const TextStyle& base, const Node& c) {
        const bool outerLink = s.inLink;
        const std::string outerHref = s.href;
        const std::u16string outerText = s.linkText;
        s.inLink = true;
        s.href = c.href;
        s.linkText.clear();
        inlineNodes(s, base, c.children);
        const std::string href = s.href;
        const std::u16string shown = s.linkText;
        s.inLink = outerLink;
        s.href = outerHref;
        s.linkText = outerText + shown;
        if (!href.empty() && u16(href) != shown && href.rfind("#", 0) != 0) {
            if (opts.links == "footnote") {
                inl::Paragraph note = inl::Paragraph::plain(u16(href), textStyle(opts.fontMono, opts.size * 0.75),
                                                            plainPstyle);
                s.p->addFootnote(std::move(note), inl::superscriptStyle(base));
                addSpecialRun(s, 4, u'}');
            } else if (opts.links == "inline") {
                emit(s, base, u"（" + u16(href) + u"）");
            }
        }
    }

    void htmlInline(InlineState& s, const TextStyle& base, const std::string& raw) {
        std::string low;
        for (char ch : lower(raw))
            if (ch != ' ') low += ch;
        if (low.rfind("<br", 0) == 0) emit(s, base, u"\n");
        else if (low == "<u>" || low == "<ins>") ++s.underline;
        else if (low == "</u>" || low == "</ins>") s.underline = std::max(0, s.underline - 1);
        else if (low == "<s>" || low == "<del>" || low == "<strike>") ++s.strike;
        else if (low == "</s>" || low == "</del>" || low == "</strike>") s.strike = std::max(0, s.strike - 1);
    }

    inl::Paragraph inlineParagraph(const std::vector<Node>& children, const TextStyle& base,
                                   const ParagraphStyle& ps) {
        inl::Paragraph p;
        p.style = ps;
        InlineState s;
        s.p = &p;
        inlineNodes(s, base, children);
        return p;
    }

    // ---- ページ ----

    page::PageSequence pageSequence() const {
        const Options& o = opts;
        page::PageSequence seq;
        Size size;
        if (!parsePaper(o.paper, o.landscape, size)) throw std::runtime_error("unknown paper: " + o.paper);
        seq.master.size = size;
        const bool vertical = !o.writing.empty() && std::tolower(static_cast<unsigned char>(o.writing[0])) == 'v';
        seq.master.writingMode = vertical ? WritingMode::VerticalRl : WritingMode::HorizontalTb;
        const std::string up = upper(o.paper);
        seq.master.margin = parseMargins(o.margin, (up == "A4" || up == "B5") ? 20.0 : 16.0);
        seq.master.columns = std::max(1, o.columns);
        // 段間は 0 なら既定の 2 字（本文の大きさの 2 倍）。決めないと段がくっつく
        seq.master.columnGap = static_cast<Pt>(o.columnGap != 0.0 ? o.columnGap : 2.0 * o.size);
        const TextStyle running = textStyle(o.fontHeading, o.size * 0.8);
        std::string header;
        if (o.hasHeader) header = o.header;
        else if (!o.title.empty()) header = "{title}";
        if (!header.empty()) {
            ParagraphStyle ps;
            ps.align = Align::Start;
            ps.firstLineIndent = 0.0f;
            page::RunningText rt;
            rt.para = inl::Paragraph::plain(u16(header), running, ps);
            rt.offset = 8 * kMm;
            seq.master.header = rt;
        }
        if (o.hasFooter && !o.footer.empty()) {
            ParagraphStyle ps;
            ps.align = Align::Center;
            ps.firstLineIndent = 0.0f;
            page::RunningText rt;
            rt.para = inl::Paragraph::plain(u16(o.footer), running, ps);
            rt.offset = 10 * kMm;
            seq.master.footer = rt;
        }
        return seq;
    }

    std::vector<page::Page> layout() { return layout(pageSequence()); }

    page::FlowLayoutOptions layoutOptions() {
        const Options& o = opts;
        page::FlowLayoutOptions lo;
        lo.fields = {{u"title", u16(o.title)}, {u"author", u16(o.author)}, {u"date", u16(o.date)}};
        lo.drawGuides = o.drawGuides;
        lo.balanceLastPage = o.balanceLastPage;
        lo.figureFormat = u16(o.figureFormat);
        lo.tableFormat = u16(o.tableFormat);
        lo.equationFormat = u16(o.equationFormat);
        lo.objects = registry.get();
        lo.footnoteMarkerFormat = u16(o.footnoteMarkerFormat);
        lo.footnoteLabelFormat = u16(o.footnoteLabelFormat);
        lo.footnotePerPage = o.footnotePerPage;
        return lo;
    }

    void collectObjectErrors() {
        if (registry)
            for (const std::string& e : registry->errors()) warnings.push_back(e);
    }

    /// シェイピングのキャッシュ（同じ Flow を幅を変えて組み直すときに使い回す）
    std::shared_ptr<inl::ShapeCache> shapeCache = std::make_shared<inl::ShapeCache>();

    std::vector<page::Page> layout(const page::PageSequence& seq) {
        page::FlowLayouter layouter(fonts);
        layouter.setShapeCache(shapeCache);
        std::vector<page::Page> pages = layouter.layout(flow, seq, layoutOptions());
        collectObjectErrors();
        return pages;
    }

    page::ContinuousDocument layoutContinuous(const page::PageMaster& master, const page::ContinuousOptions& copts) {
        page::FlowLayouter layouter(fonts);
        layouter.setShapeCache(shapeCache);
        page::ContinuousDocument doc = layouter.layoutContinuous(flow, master, layoutOptions(), copts);
        collectObjectErrors();
        return doc;
    }
};

Safety Safety::untrusted() {
    Safety s;
    s.allowCommands = false;
    s.allowNetworkPaths = false;
    s.maxFileBytes = 256ull << 20;
    s.maxImagePixels = 64ull << 20;
    return s;
}

bool reachesNetwork(const std::string& path) {
    return isNetworkPath(path) || linksToNetwork(path);
}

Converter::Converter(Options options, std::string baseDir, Value overrides, Safety safety)
    : impl_(std::make_unique<Impl>()) {
    impl_->opts = std::move(options);
    impl_->initialOpts = impl_->opts;
    impl_->baseDir = std::move(baseDir);
    impl_->overrides = std::move(overrides);
    impl_->safety = safety;
}

Converter::~Converter() = default;

const block::Flow& Converter::convert(const std::string& markdown) {
    impl_->convert(markdown);
    return impl_->flow;
}

std::vector<page::Page> Converter::layout() { return impl_->layout(); }
std::vector<page::Page> Converter::layout(const page::PageSequence& seq) { return impl_->layout(seq); }
page::ContinuousDocument Converter::layoutContinuous(const page::PageMaster& master,
                                                     const page::ContinuousOptions& copts) {
    return impl_->layoutContinuous(master, copts);
}
inl::ShapeCache& Converter::shapeCache() { return *impl_->shapeCache; }
page::PageSequence Converter::pageSequence() const { return impl_->pageSequence(); }
const block::Flow& Converter::flow() const { return impl_->flow; }
const Options& Converter::options() const { return impl_->opts; }
font::FontSet& Converter::fonts() { return impl_->fonts; }
obj::ObjectRegistry* Converter::registry() { return impl_->registry.get(); }
const std::vector<std::string>& Converter::warnings() const { return impl_->warnings; }
const std::vector<SourceRange>& Converter::sourceRanges() const { return impl_->sources; }
std::optional<text::TextEncoding> Converter::sourceEncoding() const { return impl_->sourceEncoding; }

// ------------------------------------------------------------------------------
// 入口
// ------------------------------------------------------------------------------

ConvertResult convertFile(const std::string& input, const std::string& output, const Options& options,
                          double pngDpi, const Value& overrides) {
    ConvertResult res;
    std::string text;
    if (!readFileBytes(input, text)) throw std::runtime_error("cannot read " + input);
    const fs::path in = u8path(input);
    std::error_code ec;
    fs::path absIn = fs::absolute(in, ec);
    if (ec) absIn = in;
    res.output = output;
    if (res.output.empty()) {
        fs::path o = in;
        o.replace_extension(".pdf");
        res.output = pathString(o);
    }
    using clock = std::chrono::steady_clock;
    auto secs = [](clock::time_point a, clock::time_point b) { return std::chrono::duration<double>(b - a).count(); };
    Converter conv(options, pathString(absIn.parent_path()), overrides);
    auto t0 = clock::now();
    conv.convert(text);
    auto t1 = clock::now();
    std::vector<page::Page> pages = conv.layout();
    auto t2 = clock::now();
    res.convertSeconds = secs(t0, t1);
    res.layoutSeconds = secs(t1, t2);
    res.pages = static_cast<int>(pages.size());
    res.warnings = conv.warnings();

    backend::PdfWriter w;
    if (!conv.options().title.empty()) w.setTitle(conv.options().title);
    if (!conv.options().author.empty()) w.setAuthor(conv.options().author);
    for (const page::Page& p : pages) w.addPage(p.dl);
    const std::string pdf = w.build();
    res.ok = !pdf.empty() && writeFileBytes(res.output, pdf);
    if (!res.ok) res.warnings.push_back("failed to write " + res.output);
    for (const std::string& s : w.warnings()) res.warnings.push_back(s);
    auto t3 = clock::now();
    res.pdfSeconds = secs(t2, t3);

    if (pngDpi > 0.0) {
        fs::path stem = u8path(res.output);
        stem.replace_extension();
        backend::RasterRenderer r;
        for (const page::Page& pg : pages) {
            backend::RasterOptions ro;
            ro.dpi = static_cast<float>(pngDpi);
            const backend::Bitmap bmp = r.render(pg.dl, ro);
            std::vector<uint8_t> rgba(static_cast<size_t>(bmp.width) * bmp.height * 4);
            for (size_t i = 0; i < bmp.argb.size(); ++i) {
                const uint32_t v = bmp.argb[i];
                rgba[i * 4 + 0] = static_cast<uint8_t>(v >> 16);
                rgba[i * 4 + 1] = static_cast<uint8_t>(v >> 8);
                rgba[i * 4 + 2] = static_cast<uint8_t>(v);
                rgba[i * 4 + 3] = static_cast<uint8_t>(v >> 24);
            }
            const std::string png = image::encodePng(rgba.data(), bmp.width, bmp.height);
            const std::string path = pathString(stem) + "_p" + std::to_string(pg.number) + ".png";
            if (!writeFileBytes(path, png)) res.warnings.push_back("failed to write " + path);
        }
        res.pngSeconds = secs(t3, clock::now());
    }
    return res;
}

} // namespace typeset::md
