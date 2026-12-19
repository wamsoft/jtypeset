#include "typeset/notation/notation.hpp"

#include <algorithm>
#include <cctype>

namespace typeset::notation {

namespace {

constexpr char32_t kBar = U'｜', kAsciiBar = U'|', kOpen = U'《', kClose = U'》';
constexpr char32_t kNoteOpen = U'［', kNoteHash = U'＃', kNoteClose = U'］', kGaiji = U'※';
constexpr size_t kMaxBase = 20, kMaxRuby = 50, kMaxEmphasis = 100, kMaxNote = 200;

struct Cp {
    char32_t c;
    uint32_t pos, len;
};

std::vector<Cp> decodeLine(std::string_view s) {
    std::vector<Cp> out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const auto b = [&](size_t k) { return static_cast<uint8_t>(s[k]); };
        const uint8_t c = b(i);
        char32_t v = 0xFFFD;
        size_t n = 1;
        if (c < 0x80) {
            v = c;
        } else {
            size_t want = 0;
            char32_t acc = 0, min = 0;
            if (c >= 0xC2 && c <= 0xDF) { want = 2; acc = c & 0x1F; min = 0x80; }
            else if (c >= 0xE0 && c <= 0xEF) { want = 3; acc = c & 0x0F; min = 0x800; }
            else if (c >= 0xF0 && c <= 0xF4) { want = 4; acc = c & 0x07; min = 0x10000; }
            bool ok = want > 0 && i + want <= s.size();
            for (size_t k = 1; ok && k < want; ++k) {
                if ((b(i + k) & 0xC0) != 0x80) ok = false;
                else acc = (acc << 6) | (b(i + k) & 0x3F);
            }
            if (ok && acc >= min && acc <= 0x10FFFF && !(acc >= 0xD800 && acc <= 0xDFFF)) {
                v = acc;
                n = want;
            }
        }
        out.push_back(Cp{v, static_cast<uint32_t>(i), static_cast<uint32_t>(n)});
        i += n;
    }
    return out;
}

void appendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

std::u16string toU16(std::u32string_view s) {
    std::u16string out;
    for (char32_t c : s) {
        if (c >= 0x10000) {
            out += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10));
            out += static_cast<char16_t>(0xDC00 + ((c - 0x10000) & 0x3FF));
        } else {
            out += static_cast<char16_t>(c);
        }
    }
    return out;
}

bool isBlankChar(char32_t c) { return c == U' ' || c == U'\t' || c == U'\u3000'; }

bool startsWith(std::u32string_view s, std::u32string_view p) { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }
bool endsWith(std::u32string_view s, std::u32string_view p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

/// 先頭の数（全角・半角の数字）を読む。読めなければ -1
int leadingNumber(std::u32string_view s, size_t& used) {
    int v = 0;
    used = 0;
    while (used < s.size()) {
        const char32_t c = s[used];
        int d = -1;
        if (c >= U'0' && c <= U'9') d = static_cast<int>(c - U'0');
        else if (c >= U'０' && c <= U'９') d = static_cast<int>(c - U'０');
        if (d < 0) break;
        v = v * 10 + d;
        ++used;
    }
    return used ? v : -1;
}

/// "N字下げ" などの数: s が "<数><suffix>" ならその数、違えば -1
int numberWith(std::u32string_view s, std::u32string_view suffix) {
    size_t used = 0;
    const int n = leadingNumber(s, used);
    if (n < 0 || s.substr(used) != suffix) return -1;
    return n;
}

struct MarkName {
    std::u32string_view name;
    inl::EmphasisMark mark;
};
const MarkName kMarks[] = {
    {U"傍点", inl::EmphasisMark::Sesame},
    {U"白ゴマ傍点", inl::EmphasisMark::OpenSesame},
    {U"丸傍点", inl::EmphasisMark::FilledCircle},
    {U"白丸傍点", inl::EmphasisMark::OpenCircle},
    {U"黒三角傍点", inl::EmphasisMark::FilledTriangle},
    {U"白三角傍点", inl::EmphasisMark::OpenTriangle},
    {U"二重丸傍点", inl::EmphasisMark::DoubleCircle},
    {U"蛇の目傍点", inl::EmphasisMark::Bullseye},
    {U"ばつ傍点", inl::EmphasisMark::Cross},
};
const std::u32string_view kSidelines[] = {U"傍線", U"二重傍線", U"鎖線", U"破線", U"波線"};

std::optional<inl::EmphasisMark> markOf(std::u32string_view s) {
    for (const MarkName& m : kMarks)
        if (s == m.name) return m.mark;
    return std::nullopt;
}
bool isSideline(std::u32string_view s) {
    return std::find(std::begin(kSidelines), std::end(kSidelines), s) != std::end(kSidelines);
}
/// "大見出し" "同行中見出し" "窓小見出し" → 1..3。違えば 0
int headingOf(std::u32string_view s) {
    if (startsWith(s, U"同行") || startsWith(s, U"窓")) s = s.substr(startsWith(s, U"同行") ? 2 : 1);
    if (s == U"大見出し") return 1;
    if (s == U"中見出し") return 2;
    if (s == U"小見出し") return 3;
    return 0;
}

/// 言語のコード（BCP 47 の形）: 英字で始まり、英数字・ハイフン・下線、35 字まで
bool parseLanguageCode(std::u32string_view s, std::string& code) {
    if (s.empty() || s.size() > 35) return false;
    const char32_t first = s[0];
    if (!((first >= U'a' && first <= U'z') || (first >= U'A' && first <= U'Z'))) return false;
    code.clear();
    for (char32_t c : s) {
        if (!((c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || (c >= U'0' && c <= U'9') || c == U'-' || c == U'_'))
            return false;
        code += static_cast<char>(c);
    }
    return true;
}
/// "言語 en" / "言語:en" / "言語　en-US" / "言語：en" → code
bool parseLanguageTag(std::u32string_view tag, std::string& code) {
    if (!startsWith(tag, U"言語")) return false;
    size_t i = 2;
    bool sep = false;
    while (i < tag.size() && (tag[i] == U' ' || tag[i] == U':' || tag[i] == U'\u3000' || tag[i] == U'：')) {
        ++i;
        sep = true;
    }
    return sep && parseLanguageCode(tag.substr(i), code);
}

bool isLatinLetter(char16_t c) {
    return (c >= u'A' && c <= u'Z') || (c >= u'a' && c <= u'z') || (c >= 0x00C0 && c <= 0x024F && c != 0x00D7 && c != 0x00F7) ||
           (c >= 0x1E00 && c <= 0x1EFF);
}
/// 英単語をひと続きにつなぐ字: ASCII の空白・数字・記号、Latin-1 の記号、曲がった引用符、en ダッシュまでのハイフン
bool isLatinJoiner(char16_t c) {
    return (c >= 0x20 && c <= 0x7E) || (c >= 0xA0 && c <= 0xBF) || (c >= 0x2010 && c <= 0x2013) || (c >= 0x2018 && c <= 0x201F);
}
/// 英字の続きの前に付けてよい字（開きの引用符・括弧）
bool isLatinLead(char16_t c) {
    return c == u'"' || c == u'\'' || c == u'(' || c == u'[' || c == 0x2018 || c == 0x201C || c == 0x00AB;
}
/// 英字の続きの後ろに付けてよい字（閉じの引用符、文の記号、数字、C++ C# や URL の + # /）
bool isLatinTail(char16_t c) {
    return c == u'"' || c == u'\'' || c == u')' || c == u']' || c == u'.' || c == u',' || c == u'!' || c == u'?' ||
           c == u':' || c == u';' || c == u'+' || c == u'#' || c == u'/' || c == 0x2019 || c == 0x201D || c == 0x00BB ||
           (c >= u'0' && c <= u'9');
}
bool isAsciiDigit(char16_t c) { return c >= u'0' && c <= u'9'; }
bool isAsciiAlnum(char16_t c) { return (c >= u'0' && c <= u'9') || (c >= u'A' && c <= u'Z') || (c >= u'a' && c <= u'z'); }

bool overlaps(const std::vector<inl::Annotation>& as, inl::AnnotationType t, size_t s, size_t e) {
    for (const auto& a : as)
        if (a.type == t && a.start < e && s < a.end) return true;
    return false;
}

void addAutoTateChuYoko(Line& b, int maxDigits) {
    const std::u16string& t = b.text;
    auto taken = [&](size_t s, size_t e) {
        return overlaps(b.annotations, inl::AnnotationType::Ruby, s, e) ||
               overlaps(b.annotations, inl::AnnotationType::TateChuYoko, s, e);
    };
    std::vector<inl::Annotation> add;
    for (size_t i = 0; i < t.size();) {
        size_t j = i;
        if (isAsciiDigit(t[i])) {
            while (j < t.size() && isAsciiDigit(t[j])) ++j;
            const bool before = i > 0 && (isAsciiAlnum(t[i - 1]) || t[i - 1] == u'.' || t[i - 1] == u',');
            const bool after = j < t.size() && (isAsciiAlnum(t[j]) || t[j] == u'.' || t[j] == u',');
            if (j - i <= static_cast<size_t>(std::max(0, maxDigits)) && !before && !after && !taken(i, j))
                add.push_back(inl::Annotation::tateChuYoko(i, j));
            i = j;
        } else if ((t[i] == u'!' || t[i] == u'?') && i + 1 < t.size() && (t[i + 1] == u'!' || t[i + 1] == u'?')) {
            j = i + 2;
            const bool more = (i > 0 && (t[i - 1] == u'!' || t[i - 1] == u'?')) || (j < t.size() && (t[j] == u'!' || t[j] == u'?'));
            if (!more && !taken(i, j)) add.push_back(inl::Annotation::tateChuYoko(i, j));
            i = j;
        } else {
            ++i;
        }
    }
    b.annotations.insert(b.annotations.end(), add.begin(), add.end());
}

/// 1 行を解く作業場
class LineParser {
public:
    LineParser(std::string_view line, State& state, const Options& o, bool collect)
        : line_(line), state_(state), o_(o), collect_(collect), start_(state), cps_(decodeLine(line)) {}

    Line run() {
        size_t k = 0;
        while (k < cps_.size()) k = step(k);
        finish();
        return std::move(out_);
    }

private:
    std::string_view line_;
    State& state_;
    const Options& o_;
    bool collect_;
    const State start_;
    std::vector<Cp> cps_;
    Line out_;
    size_t kanjiRun_ = SIZE_MAX;   // 本文の末尾に続く漢字の始まり（UTF-16）
    bool sawNote_ = false;
    bool lineIndent_ = false;      // ［＃N字下げ］ がこの行にあった
    std::optional<float> lineEndAlign_;

    // 開いている範囲（［＃傍点］…［＃傍点終わり］ など）
    struct Open {
        std::u32string name;
        size_t start;
    };
    std::vector<Open> opens_;
    // ［＃言語］
    size_t langStart_ = SIZE_MAX;
    std::string langCode_;

    uint32_t posOf(size_t k) const { return k < cps_.size() ? cps_[k].pos : static_cast<uint32_t>(line_.size()); }
    void markup(size_t k0, size_t k1, MarkupKind kind) {
        if (collect_ && k1 > k0) out_.markup.push_back(MarkupSpan{posOf(k0), posOf(k1), kind});
    }
    size_t at() const { return out_.text.size(); }

    void emitCp(char32_t c, uint32_t pos) {
        const size_t u = at();
        if (c >= 0x10000) {
            out_.text += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10));
            out_.text += static_cast<char16_t>(0xDC00 + ((c - 0x10000) & 0x3FF));
            out_.sourceOfUnit.push_back(pos);
            out_.sourceOfUnit.push_back(pos);
        } else {
            out_.text += static_cast<char16_t>(c);
            out_.sourceOfUnit.push_back(pos);
        }
        if (isRubyKanji(c)) {
            if (kanjiRun_ == SIZE_MAX) kanjiRun_ = u;
        } else {
            kanjiRun_ = SIZE_MAX;
        }
    }
    void emit(const Cp& cp) { emitCp(cp.c, cp.pos); }

    std::u16string textOf(size_t k0, size_t k1) const {
        std::u32string s;
        for (size_t k = k0; k < k1; ++k) s += cps_[k].c;
        return toU16(s);
    }

    /// k の 《 に対する 》（間は 1..kMaxRuby 字、括弧と縦線を含まない）。無ければ SIZE_MAX
    size_t findRubyClose(size_t k) const {
        for (size_t m = k + 1; m < cps_.size() && m - k - 1 <= kMaxRuby; ++m) {
            if (cps_[m].c == kClose) return m > k + 1 ? m : SIZE_MAX;
            if (cps_[m].c == kOpen || cps_[m].c == kBar || cps_[m].c == kAsciiBar) return SIZE_MAX;
        }
        return SIZE_MAX;
    }

    /// k の ［＃ に対する ］。無ければ SIZE_MAX
    size_t findNoteClose(size_t k) const {
        if (k + 1 >= cps_.size() || cps_[k].c != kNoteOpen || cps_[k + 1].c != kNoteHash) return SIZE_MAX;
        for (size_t m = k + 2; m < cps_.size() && m - k <= kMaxNote; ++m)
            if (cps_[m].c == kNoteClose) return m;
        return SIZE_MAX;
    }

    std::u32string noteText(size_t k, size_t end) const {
        std::u32string s;
        for (size_t m = k + 2; m < end; ++m) s += cps_[m].c;
        return s;
    }

    size_t step(size_t k) {
        const char32_t c = cps_[k].c;

        // ※［＃…、U+XXXX、…］ 外字
        if (c == kGaiji && o_.aozora) {
            const size_t end = findNoteClose(k + 1);
            if (end != SIZE_MAX) {
                const std::u32string note = noteText(k + 1, end);
                const size_t u = note.find(U"U+");
                if (u != std::u32string::npos) {
                    char32_t v = 0;
                    size_t n = 0;
                    for (size_t i = u + 2; i < note.size() && n < 6; ++i, ++n) {
                        const char32_t h = note[i];
                        int d = -1;
                        if (h >= U'0' && h <= U'9') d = static_cast<int>(h - U'0');
                        else if (h >= U'A' && h <= U'F') d = static_cast<int>(h - U'A' + 10);
                        else if (h >= U'a' && h <= U'f') d = static_cast<int>(h - U'a' + 10);
                        if (d < 0) break;
                        v = v * 16 + static_cast<char32_t>(d);
                    }
                    if (n >= 4 && v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF)) {
                        markup(k, end + 1, MarkupKind::Note);
                        emitCp(v, cps_[k].pos);
                        return end + 1;
                    }
                }
                // 符号位置が無い外字: ※ を残し、注記は表示しない
                emit(cps_[k]);
                markup(k + 1, end + 1, MarkupKind::Note);
                sawNote_ = true;
                return end + 1;
            }
        }

        // ［＃…］
        if (c == kNoteOpen) {
            const size_t end = findNoteClose(k);
            if (end != SIZE_MAX) {
                const std::u32string note = noteText(k, end);
                std::string code;
                const bool language = note == U"言語終わり" || parseLanguageTag(note, code);
                if (language || o_.aozora) {
                    markup(k, end + 1, MarkupKind::Note);
                    sawNote_ = true;
                    applyNote(note);
                    kanjiRun_ = SIZE_MAX;
                    return end + 1;
                }
            }
        }

        // ｜親文字《ルビ》・｜《
        if (c == kBar || c == kAsciiBar) {
            if (k + 1 < cps_.size() && cps_[k + 1].c == kOpen) {   // ｜《 は 《 をそのまま
                markup(k, k + 1, MarkupKind::Marker);
                emit(cps_[k + 1]);
                kanjiRun_ = SIZE_MAX;
                return k + 2;
            }
            size_t open = SIZE_MAX;
            for (size_t m = k + 1; m < cps_.size() && m - k - 1 <= kMaxBase; ++m) {
                if (cps_[m].c == kOpen) { open = m; break; }
                if (cps_[m].c == kClose || cps_[m].c == kBar || cps_[m].c == kAsciiBar) break;
            }
            const size_t close = open != SIZE_MAX && open > k + 1 ? findRubyClose(open) : SIZE_MAX;
            if (close != SIZE_MAX) {
                markup(k, k + 1, MarkupKind::Marker);
                const size_t u0 = at();
                for (size_t m = k + 1; m < open; ++m) emit(cps_[m]);
                out_.annotations.push_back(inl::Annotation::ruby(u0, at(), textOf(open + 1, close)));
                markup(open, open + 1, MarkupKind::Marker);
                markup(open + 1, close, MarkupKind::Ruby);
                markup(close, close + 1, MarkupKind::Marker);
                kanjiRun_ = SIZE_MAX;
                return close + 1;
            }
            emit(cps_[k]);
            return k + 1;
        }

        if (c == kOpen) {
            // 《《傍点》》
            if (k + 1 < cps_.size() && cps_[k + 1].c == kOpen) {
                size_t end = SIZE_MAX;
                for (size_t m = k + 2; m + 1 < cps_.size() && m - k - 2 <= kMaxEmphasis; ++m) {
                    if (cps_[m].c == kClose && cps_[m + 1].c == kClose) { end = m; break; }
                    if (cps_[m].c == kOpen) break;
                }
                if (end != SIZE_MAX && end > k + 2) {
                    markup(k, k + 2, MarkupKind::Marker);
                    const size_t u0 = at();
                    for (size_t m = k + 2; m < end; ++m) emit(cps_[m]);
                    out_.annotations.push_back(inl::Annotation::emphasis(u0, at()));
                    markup(k + 2, end, MarkupKind::Emphasis);
                    markup(end, end + 2, MarkupKind::Marker);
                    kanjiRun_ = SIZE_MAX;
                    return end + 2;
                }
            } else if (kanjiRun_ != SIZE_MAX) {   // 漢字《かんじ》
                const size_t close = findRubyClose(k);
                if (close != SIZE_MAX) {
                    // 親文字は漢字の続きの末尾 kMaxBase 字まで（サロゲートの途中で切らない）
                    size_t base = kanjiRun_;
                    if (at() - base > kMaxBase) {
                        base = at() - kMaxBase;
                        if (base > kanjiRun_ && (out_.text[base] & 0xFC00) == 0xDC00) ++base;
                    }
                    out_.annotations.push_back(inl::Annotation::ruby(base, at(), textOf(k + 1, close)));
                    markup(k, k + 1, MarkupKind::Marker);
                    markup(k + 1, close, MarkupKind::Ruby);
                    markup(close, close + 1, MarkupKind::Marker);
                    kanjiRun_ = SIZE_MAX;
                    return close + 1;
                }
            }
        }

        emit(cps_[k]);
        return k + 1;
    }

    // ---- 注記 ----

    /// 本文の [start, end) に、名前の指す装飾を付ける
    bool applyDecoration(std::u32string_view what, size_t start, size_t end) {
        if (end <= start) return true;
        bool left = false;
        if (startsWith(what, U"左に")) {
            left = true;
            what = what.substr(2);
        }
        if (const auto mark = markOf(what)) {
            out_.annotations.push_back(inl::Annotation::emphasis(start, end, *mark, 0.5f, left));
            return true;
        }
        if (isSideline(what)) {
            out_.styles.push_back(StyleSpan{start, end, SpanStyle::Sideline, left});
            return true;
        }
        if (left) return false;
        if (what == U"太字") {
            out_.styles.push_back(StyleSpan{start, end, SpanStyle::Bold});
            return true;
        }
        if (what == U"斜体") {
            out_.styles.push_back(StyleSpan{start, end, SpanStyle::Italic});
            return true;
        }
        if (what == U"縦中横") {
            if (o_.vertical) out_.annotations.push_back(inl::Annotation::tateChuYoko(start, end));
            return true;
        }
        if (const int h = headingOf(what)) {
            out_.role = LineRole::Heading;
            out_.headingLevel = h;
            return true;
        }
        return false;
    }

    /// 「X」… の前を指す注記。X を本文の注記より前で最も近い所に探す
    bool applyForward(std::u32string_view note) {
        if (!startsWith(note, U"「")) return false;
        // 「X」に… / 「X」は… / 「X」の左に… の 」 を探す（X に 」 を含むこともあるので、後ろが に・は・の のものを前から）
        for (size_t q = note.find(U'」', 1); q != std::u32string_view::npos; q = note.find(U'」', q + 1)) {
            const std::u32string_view rest = note.substr(q + 1);
            if (rest.empty() || (rest[0] != U'に' && rest[0] != U'は' && rest[0] != U'の')) continue;
            const std::u16string target = toU16(note.substr(1, q - 1));
            if (target.empty()) return false;
            const size_t pos = out_.text.rfind(target);
            if (pos == std::u16string::npos) return true;   // 指す文字列が無い: 注記ごと無視
            const size_t end = pos + target.size();

            // 「X」に「Y」のルビ / 「X」の左に「Y」のルビ（左は当面右に付ける）
            std::u32string_view r = rest;
            if (startsWith(r, U"の左に")) r = r.substr(3);
            else r = r.substr(1);
            if (startsWith(r, U"「") && endsWith(r, U"」のルビ") && r.size() > 5) {
                const std::u16string ruby = toU16(r.substr(1, r.size() - 1 - 4));
                if (!ruby.empty() && !overlaps(out_.annotations, inl::AnnotationType::Ruby, pos, end))
                    out_.annotations.push_back(inl::Annotation::ruby(pos, end, ruby));
                return true;
            }
            std::u32string what(rest.substr(1));
            if (rest[0] == U'の') {
                if (!startsWith(rest, U"の左に")) return false;
                what = U"左に" + std::u32string(rest.substr(3));
            }
            return applyDecoration(what, pos, end);
        }
        return false;
    }

    bool isRangeName(std::u32string_view s) const {
        std::u32string_view w = s;
        if (startsWith(w, U"左に")) w = w.substr(2);
        return markOf(w) || isSideline(w) || (s == w && (w == U"太字" || w == U"斜体" || w == U"縦中横" || headingOf(w)));
    }

    void closeRange(size_t index, size_t end) {
        const Open o = opens_[index];
        opens_.erase(opens_.begin() + static_cast<std::ptrdiff_t>(index));
        applyDecoration(o.name, o.start, end);
    }

    void applyNote(std::u32string_view note) {
        // 言語
        std::string code;
        if (note == U"言語終わり") {
            closeLanguage();
            return;
        }
        if (parseLanguageTag(note, code)) {
            closeLanguage();
            langStart_ = at();
            langCode_ = code;
            return;
        }
        if (applyForward(note)) return;

        // 改ページ
        if (note == U"改ページ" || note == U"改丁" || note == U"改見開き") {
            out_.pageBreakBefore = true;
            return;
        }
        if (note == U"改段") {
            out_.columnBreakBefore = true;
            return;
        }

        // 行をまたぐ指定
        if (note == U"ここから太字") { state_.bold = true; return; }
        if (note == U"ここで太字終わり") { state_.bold = false; return; }
        if (note == U"ここから斜体") { state_.italic = true; return; }
        if (note == U"ここで斜体終わり") { state_.italic = false; return; }
        if (note == U"ここで字下げ終わり") { state_.indent = false; state_.indentEm = state_.wrapIndentEm = 0; return; }
        if (note == U"ここから地付き") { state_.endAlignEm = 0.0f; return; }
        if (note == U"ここで地付き終わり" || note == U"ここで字上げ終わり") { state_.endAlignEm.reset(); return; }
        if (startsWith(note, U"ここから地から")) {
            const int n = numberWith(note.substr(7), U"字上げ");
            if (n >= 0) { state_.endAlignEm = static_cast<float>(n); return; }
        }
        if (startsWith(note, U"ここから改行天付き、折り返して")) {
            const int n = numberWith(note.substr(15), U"字下げ");
            if (n >= 0) {
                state_.indent = true;
                state_.indentEm = 0;
                state_.wrapIndentEm = static_cast<float>(n);
                return;
            }
        }
        if (startsWith(note, U"ここから")) {
            std::u32string_view r = note.substr(4);
            const size_t comma = r.find(U'、');
            const int n = numberWith(r.substr(0, comma), U"字下げ");
            int m = n;
            if (n >= 0 && comma != std::u32string_view::npos) {
                const std::u32string_view w = r.substr(comma + 1);
                m = startsWith(w, U"折り返して") ? numberWith(w.substr(5), U"字下げ") : -1;
            }
            if (n >= 0 && m >= 0) {
                state_.indent = true;
                state_.indentEm = static_cast<float>(n);
                state_.wrapIndentEm = static_cast<float>(m);
                return;
            }
        }

        // この行だけの指定
        if (const int n = numberWith(note, U"字下げ"); n >= 0) {
            lineIndent_ = true;
            out_.indentEm = out_.wrapIndentEm = static_cast<float>(n);
            return;
        }
        if (note == U"地付き") { lineEndAlign_ = 0.0f; return; }
        if (startsWith(note, U"地から")) {
            const int n = numberWith(note.substr(3), U"字上げ");
            if (n >= 0) { lineEndAlign_ = static_cast<float>(n); return; }
        }

        // 範囲（［＃傍点］…［＃傍点終わり］）
        if (endsWith(note, U"終わり")) {
            const std::u32string_view name = note.substr(0, note.size() - 3);
            for (size_t i = opens_.size(); i-- > 0;) {
                if (opens_[i].name == name) {
                    closeRange(i, at());
                    return;
                }
            }
            return;
        }
        if (isRangeName(note)) {
            opens_.push_back(Open{std::u32string(note), at()});
            return;
        }
        // 読めない注記は表示しない
    }

    void closeLanguage() {
        if (langStart_ != SIZE_MAX && at() > langStart_) out_.languages.push_back(LanguageSpan{langStart_, at(), langCode_});
        langStart_ = SIZE_MAX;
    }

    void finish() {
        closeLanguage();
        while (!opens_.empty()) closeRange(opens_.size() - 1, at());   // 終わりの無い範囲は行末まで
        out_.sourceOfUnit.push_back(static_cast<uint32_t>(line_.size()));

        // 行をまたぐ指定: この行で始まったものは効かせ、この行で終わったものは行の頭の状態で効かせる
        const State& s = state_.indent || !start_.indent ? state_ : start_;
        if (!lineIndent_ && s.indent) {
            out_.indentEm = s.indentEm;
            out_.wrapIndentEm = s.wrapIndentEm;
        }
        out_.endAlignEm = lineEndAlign_ ? lineEndAlign_ : (state_.endAlignEm ? state_.endAlignEm : start_.endAlignEm);
        const bool bold = state_.bold || start_.bold, italic = state_.italic || start_.italic;
        if (!out_.text.empty()) {
            if (bold) out_.styles.push_back(StyleSpan{0, out_.text.size(), SpanStyle::Bold});
            if (italic) out_.styles.push_back(StyleSpan{0, out_.text.size(), SpanStyle::Italic});
        }

        const bool blank = std::all_of(out_.text.begin(), out_.text.end(), [](char16_t c) { return isBlankChar(c); });
        if (blank) {
            out_.role = sawNote_ ? LineRole::Hidden : LineRole::Blank;
            out_.headingLevel = 0;
        }
        // 自動の縦中横（桁数 0 でも !? は付ける）
        if (o_.vertical) addAutoTateChuYoko(out_, std::clamp(o_.tcyDigits, 0, 4));
        std::sort(out_.annotations.begin(), out_.annotations.end(),
                  [](const inl::Annotation& a, const inl::Annotation& b) { return a.start < b.start; });
        std::sort(out_.languages.begin(), out_.languages.end(),
                  [](const LanguageSpan& a, const LanguageSpan& b) { return a.start < b.start; });
    }
};

} // namespace

bool isRubyKanji(char32_t c) {
    return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0x20000 && c <= 0x3FFFF) || c == U'々' || c == U'〆' || c == U'〇' || c == U'ヶ' || c == U'仝' ||
           c == U'〻';
}

size_t Line::unitOfSource(uint32_t byte) const {
    const auto it = std::lower_bound(sourceOfUnit.begin(), sourceOfUnit.end(), byte);
    return std::min(static_cast<size_t>(it - sourceOfUnit.begin()), text.size());
}

Line parseLine(std::string_view utf8Line, State& state, const Options& options, bool collectMarkup) {
    LineParser p(utf8Line, state, options, collectMarkup);
    return p.run();
}

std::optional<std::string> documentLanguage(std::string_view utf8Line) {
    const std::vector<Cp> cps = decodeLine(utf8Line);
    size_t a = 0, b = cps.size();
    while (a < b && isBlankChar(cps[a].c)) ++a;
    while (b > a && isBlankChar(cps[b - 1].c)) --b;
    if (b - a < 3 || cps[a].c != kNoteOpen || cps[a + 1].c != kNoteHash || cps[b - 1].c != kNoteClose) return std::nullopt;
    std::u32string tag;
    for (size_t k = a + 2; k + 1 < b; ++k) {
        if (cps[k].c == kNoteClose) return std::nullopt;
        tag += cps[k].c;
    }
    std::string code;
    if (!parseLanguageTag(tag, code)) return std::nullopt;
    return code;
}

std::vector<LanguageSpan> languageRuns(const Line& b, const std::string& latinLanguage) {
    const std::u16string& t = b.text;
    std::vector<LanguageSpan> spans = b.languages;
    if (!latinLanguage.empty()) {
        std::vector<LanguageSpan> autoSpans;
        auto scanGap = [&](size_t from, size_t to) {
            for (size_t i = from; i < to;) {
                if (!isLatinLetter(t[i]) && !isLatinJoiner(t[i])) {
                    ++i;
                    continue;
                }
                size_t j = i;
                while (j < to && (isLatinLetter(t[j]) || isLatinJoiner(t[j]))) ++j;
                size_t first = i, last = j;
                while (first < j && !isLatinLetter(t[first])) ++first;
                while (last > first && !isLatinLetter(t[last - 1])) --last;
                if (first < last) {
                    while (first > i && isAsciiDigit(t[first - 1])) --first;   // 1990s・3D の数字は語に付く
                    while (first > i && isLatinLead(t[first - 1])) --first;
                    while (last < j && isLatinTail(t[last])) ++last;
                    autoSpans.push_back(LanguageSpan{first, last, latinLanguage});
                }
                i = j;
            }
        };
        size_t gapStart = 0;
        for (const LanguageSpan& s : b.languages) {
            scanGap(gapStart, s.start);
            gapStart = s.end;
        }
        scanGap(gapStart, t.size());
        spans.insert(spans.end(), autoSpans.begin(), autoSpans.end());
        std::sort(spans.begin(), spans.end(), [](const LanguageSpan& x, const LanguageSpan& y) { return x.start < y.start; });
    }
    std::vector<LanguageSpan> runs;
    size_t at = 0;
    for (const LanguageSpan& s : spans) {
        if (s.start > at) runs.push_back(LanguageSpan{at, s.start, {}});
        runs.push_back(s);
        at = s.end;
    }
    if (at < t.size() || runs.empty()) runs.push_back(LanguageSpan{at, t.size(), {}});
    return runs;
}

std::vector<std::pair<size_t, size_t>> uprightAbbreviations(const Line& b, int maxLetters) {
    std::vector<std::pair<size_t, size_t>> out;
    if (maxLetters <= 0) return out;
    const std::u16string& t = b.text;
    auto isCap = [](char16_t c) { return c >= u'A' && c <= u'Z'; };
    auto isAsciiLetter = [](char16_t c) { return (c >= u'A' && c <= u'Z') || (c >= u'a' && c <= u'z'); };
    auto covered = [&](size_t s, size_t e) {
        return overlaps(b.annotations, inl::AnnotationType::Ruby, s, e) ||
               overlaps(b.annotations, inl::AnnotationType::TateChuYoko, s, e);
    };
    for (size_t i = 0; i < t.size();) {
        if (!isCap(t[i])) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < t.size() && isCap(t[j])) ++j;
        // 隣、または空白・記号を越えた最も近い字が英字・数字なら正立させない（PDFs・iOS・Wi-Fi・"He said I am"）
        size_t before = i, after = j;
        const bool touches = (i > 0 && (isAsciiAlnum(t[i - 1]) || t[i - 1] == u'-')) ||
                             (j < t.size() && (isAsciiAlnum(t[j]) || t[j] == u'-'));
        auto skippable = [&](char16_t c) { return c == u' ' || (c < 0x80 && std::ispunct(static_cast<unsigned char>(c)) && c != u'('); };
        while (before > 0 && skippable(t[before - 1])) --before;
        while (after < t.size() && skippable(t[after])) ++after;
        const bool phrase = (before < i && before > 0 && isAsciiLetter(t[before - 1])) ||
                            (after > j && after < t.size() && isAsciiLetter(t[after]));
        if (j - i <= static_cast<size_t>(maxLetters) && !touches && !phrase && !covered(i, j)) out.emplace_back(i, j);
        i = j;
    }
    return out;
}

} // namespace typeset::notation
