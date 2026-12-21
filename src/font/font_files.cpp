#include "typeset/font/font_files.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>

namespace fs = std::filesystem;

namespace typeset::font {
namespace {

fs::path fromUtf8(const std::string& s) { return fs::u8path(s); }
std::string toUtf8(const fs::path& p) { return p.u8string(); }

uint16_t rd16(const unsigned char* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }
uint32_t rd32(const unsigned char* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}
constexpr uint32_t tag(char a, char b, char c, char d) {
    return (static_cast<uint32_t>(static_cast<unsigned char>(a)) << 24) |
           (static_cast<uint32_t>(static_cast<unsigned char>(b)) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(c)) << 8) | static_cast<uint32_t>(static_cast<unsigned char>(d));
}

/// UTF-16BE → UTF-8
std::string utf16beToUtf8(const unsigned char* p, size_t len) {
    std::string out;
    for (size_t i = 0; i + 1 < len; i += 2) {
        uint32_t cp = rd16(p + i);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 3 < len) {
            const uint32_t lo = rd16(p + i + 2);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

/// ファイルの一部を読む（足りなければ false）
bool readAt(std::ifstream& f, uint64_t off, size_t len, std::string& out) {
    out.assign(len, '\0');
    f.clear();
    f.seekg(static_cast<std::streamoff>(off));
    if (!f) return false;
    f.read(&out[0], static_cast<std::streamsize>(len));
    return static_cast<size_t>(f.gcount()) == len;
}

/// table directory（off の位置）から 1 face 分を読む
bool readFace(std::ifstream& f, uint64_t fileSize, uint32_t off, FontFileFace& out) {
    std::string head;
    if (!readAt(f, off, 12, head)) return false;
    const auto* h = reinterpret_cast<const unsigned char*>(head.data());
    const uint32_t ver = rd32(h);
    if (ver != 0x00010000u && ver != tag('O', 'T', 'T', 'O') && ver != tag('t', 'r', 'u', 'e')) return false;
    const uint16_t numTables = rd16(h + 4);
    std::string dir;
    if (!readAt(f, uint64_t(off) + 12, size_t(numTables) * 16, dir)) return false;
    const auto* d = reinterpret_cast<const unsigned char*>(dir.data());
    uint32_t nameOff = 0, nameLen = 0, os2Off = 0, os2Len = 0, headOff = 0, headLen = 0;
    for (uint16_t i = 0; i < numTables; ++i) {
        const unsigned char* rec = d + size_t(i) * 16;
        const uint32_t t = rd32(rec);
        const uint32_t o = rd32(rec + 8);
        const uint32_t l = rd32(rec + 12);
        if (uint64_t(o) + l > fileSize) continue;
        if (t == tag('n', 'a', 'm', 'e')) { nameOff = o; nameLen = l; }
        else if (t == tag('O', 'S', '/', '2')) { os2Off = o; os2Len = l; }
        else if (t == tag('h', 'e', 'a', 'd')) { headOff = o; headLen = l; }
    }
    // name
    std::string name;
    if (nameOff && nameLen >= 6 && readAt(f, nameOff, nameLen, name)) {
        const auto* nt = reinterpret_cast<const unsigned char*>(name.data());
        const uint16_t count = rd16(nt + 2);
        const uint16_t stringOff = rd16(nt + 4);
        std::string fam, typoFam, sub, typoSub;
        for (uint16_t i = 0; i < count; ++i) {
            const size_t rec = 6 + size_t(i) * 12;
            if (rec + 12 > nameLen) break;
            const uint16_t platform = rd16(nt + rec);
            const uint16_t nameId = rd16(nt + rec + 6);
            const uint16_t len = rd16(nt + rec + 8);
            const uint16_t sOff = rd16(nt + rec + 10);
            if (nameId != 1 && nameId != 2 && nameId != 16 && nameId != 17) continue;
            const size_t at = size_t(stringOff) + sOff;
            if (at + len > nameLen) continue;
            std::string value;
            if (platform == 3 || platform == 0) value = utf16beToUtf8(nt + at, len);
            else value.assign(reinterpret_cast<const char*>(nt + at), len);
            if (value.empty()) continue;
            // Windows（platform 3）の名前を優先する
            switch (nameId) {
                case 1: if (fam.empty() || platform == 3) fam = value; break;
                case 2: if (sub.empty() || platform == 3) sub = value; break;
                case 16: if (typoFam.empty() || platform == 3) typoFam = value; break;
                case 17: if (typoSub.empty() || platform == 3) typoSub = value; break;
                default: break;
            }
        }
        out.family = !typoFam.empty() ? typoFam : fam;
        out.subfamily = !typoSub.empty() ? typoSub : sub;
    }
    if (out.family.empty()) return false;
    // OS/2 usWeightClass / fsSelection（無ければ head.macStyle）
    std::string t;
    if (os2Off && os2Len >= 64 && readAt(f, os2Off, 64, t)) {
        const auto* p = reinterpret_cast<const unsigned char*>(t.data());
        const uint16_t w = rd16(p + 4);
        if (w >= 1 && w <= 1000) out.weight = w < 100 ? w * 100 : w;
        out.italic = (rd16(p + 62) & 0x01) != 0;
    } else if (headOff && headLen >= 46 && readAt(f, headOff, 46, t)) {
        const uint16_t macStyle = rd16(reinterpret_cast<const unsigned char*>(t.data()) + 44);
        if (macStyle & 0x01) out.weight = 700;
        out.italic = (macStyle & 0x02) != 0;
    }
    return true;
}

std::string envUtf8(const char* name) {
#ifdef _WIN32
    const std::wstring w(name, name + std::char_traits<char>::length(name));
    wchar_t* v = nullptr;
    size_t n = 0;
    if (_wdupenv_s(&v, &n, w.c_str()) != 0 || !v) return std::string();
    std::string out = toUtf8(fs::path(v));
    free(v);
    return out;
#else
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

std::string join(const std::string& base, std::initializer_list<const char*> parts) {
    fs::path p = fromUtf8(base);
    for (const char* s : parts) p /= fromUtf8(s);
    return toUtf8(p);
}

} // namespace

bool isFontFileName(const std::string& path) {
    std::string ext = toUtf8(fromUtf8(path).extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".ttf" || ext == ".otf" || ext == ".ttc" || ext == ".otc";
}

bool readFontFaces(const std::string& path, std::vector<FontFileFace>& out) {
    std::ifstream f(fromUtf8(path), std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const uint64_t size = static_cast<uint64_t>(f.tellg());
    std::string head;
    if (size < 12 || !readAt(f, 0, 12, head)) return false;
    const auto* h = reinterpret_cast<const unsigned char*>(head.data());
    bool any = false;
    if (rd32(h) == tag('t', 't', 'c', 'f')) {
        const uint32_t numFonts = std::min<uint32_t>(rd32(h + 8), 256);
        std::string offs;
        if (!readAt(f, 12, size_t(numFonts) * 4, offs)) return false;
        for (uint32_t i = 0; i < numFonts; ++i) {
            FontFileFace face;
            face.path = path;
            face.faceIndex = static_cast<int>(i);
            if (readFace(f, size, rd32(reinterpret_cast<const unsigned char*>(offs.data()) + size_t(i) * 4), face)) {
                out.push_back(std::move(face));
                any = true;
            }
        }
    } else {
        FontFileFace face;
        face.path = path;
        if (readFace(f, size, 0, face)) {
            out.push_back(std::move(face));
            any = true;
        }
    }
    return any;
}

std::vector<FontFileFace> scanFontDirs(const std::vector<std::string>& dirs, bool recursive) {
    std::vector<FontFileFace> out;
    std::set<std::string> seen;   // 正規化したファイルのパス
    auto visit = [&](const fs::path& file) {
        std::error_code ec;
        const fs::path canon = fs::weakly_canonical(file, ec);
        if (!seen.insert(toUtf8(ec ? file : canon)).second) return;
        readFontFaces(toUtf8(file), out);
    };
    for (const std::string& d : dirs) {
        std::error_code ec;
        const fs::path dir = fromUtf8(d);
        if (!fs::is_directory(dir, ec)) continue;
        if (recursive) {
            fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
            for (; !ec && it != end; it.increment(ec)) {
                std::error_code fe;
                if (it->is_regular_file(fe) && isFontFileName(toUtf8(it->path()))) visit(it->path());
            }
        } else {
            for (const fs::directory_entry& e : fs::directory_iterator(dir, ec)) {
                std::error_code fe;
                if (e.is_regular_file(fe) && isFontFileName(toUtf8(e.path()))) visit(e.path());
            }
        }
    }
    return out;
}

std::vector<std::string> sharedFontDirs() {
    std::vector<std::string> out;
    const std::string user = userSharedFontDir();
    if (!user.empty()) out.push_back(user);
#if defined(_WIN32)
    const std::string pd = envUtf8("ProgramData");
    if (!pd.empty()) out.push_back(join(pd, {"wamsoft", "fonts"}));
#elif defined(__APPLE__)
    out.push_back("/Library/Application Support/wamsoft/fonts");
#else
    out.push_back("/usr/share/wamsoft/fonts");
#endif
    return out;
}

std::string userSharedFontDir() {
#if defined(_WIN32)
    const std::string local = envUtf8("LOCALAPPDATA");
    return local.empty() ? std::string() : join(local, {"wamsoft", "fonts"});
#elif defined(__APPLE__)
    const std::string home = envUtf8("HOME");
    return home.empty() ? std::string() : join(home, {"Library", "Application Support", "wamsoft", "fonts"});
#else
    std::string data = envUtf8("XDG_DATA_HOME");
    if (data.empty()) {
        const std::string home = envUtf8("HOME");
        if (home.empty()) return std::string();
        data = join(home, {".local", "share"});
    }
    return join(data, {"wamsoft", "fonts"});
#endif
}

std::vector<std::string> systemFontDirs() {
    std::vector<std::string> cand;
#if defined(_WIN32)
    std::string win = envUtf8("WINDIR");
    if (win.empty()) win = envUtf8("SystemRoot");
    if (!win.empty()) cand.push_back(join(win, {"Fonts"}));
    const std::string local = envUtf8("LOCALAPPDATA");
    if (!local.empty()) cand.push_back(join(local, {"Microsoft", "Windows", "Fonts"}));
#elif defined(__APPLE__)
    cand.push_back("/System/Library/Fonts");
    cand.push_back("/Library/Fonts");
    const std::string home = envUtf8("HOME");
    if (!home.empty()) cand.push_back(join(home, {"Library", "Fonts"}));
#else
    const std::string home = envUtf8("HOME");
    std::string data = envUtf8("XDG_DATA_HOME");
    if (data.empty() && !home.empty()) data = join(home, {".local", "share"});
    if (!data.empty()) cand.push_back(join(data, {"fonts"}));
    if (!home.empty()) cand.push_back(join(home, {".fonts"}));
    cand.push_back("/usr/local/share/fonts");
    cand.push_back("/usr/share/fonts");
#endif
    std::vector<std::string> out;
    for (const std::string& d : cand) {
        std::error_code ec;
        if (fs::is_directory(fromUtf8(d), ec)) out.push_back(d);
    }
    return out;
}

std::vector<std::string> fontPathFromEnv(const char* name) {
    std::vector<std::string> out;
    const std::string v = envUtf8(name);
    std::string cur;
    auto flush = [&]() {
        while (!cur.empty() && (cur.front() == ' ' || cur.front() == '\t')) cur.erase(cur.begin());
        while (!cur.empty() && (cur.back() == ' ' || cur.back() == '\t')) cur.pop_back();
        if (!cur.empty()) out.push_back(cur);
        cur.clear();
    };
    for (char c : v) {
#ifdef _WIN32
        const bool sep = c == ';';   // C:\ の ':' で切らない
#else
        const bool sep = c == ';' || c == ':';
#endif
        if (sep) flush();
        else cur.push_back(c);
    }
    flush();
    return out;
}

} // namespace typeset::font
