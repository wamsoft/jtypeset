/**
 * md_viewer — Markdown ビューワー（段 1 の試作。ビューワー化検討.md §10 段 1）
 *
 * ライブラリは変えずに、Markdown を縦長の 1 ページ（§3.1 案 A: 高さ 200 万 pt、柱・ノンブルなし、1 段、横組み）に組み、
 * SDL3 の窓に見えている所だけを RasterRenderer で描く。費用を測るための試作で、次を確かめる:
 *   - 間引き無しの 1 フレームの時間（表示リストの全要素を走査する費用）
 *   - グリフキャッシュが温まった後の 1 画面の時間
 *   - 拡大率を変えたときの作り直しの時間
 * 比べるために、ビューワーの側だけで行う粗い間引き（要素を上端で 1000pt の帯に分け、見えている帯だけ描く）も持つ。
 *
 *     md_viewer report.md                 # 窓で見る
 *     md_viewer big.md --bench            # 窓を出さずに測る
 *     md_viewer report.md --snapshot a.png --scroll 400
 *
 * 窓での操作: ホイール・↑↓・PageUp/PageDown・Home/End でスクロール、Ctrl+ホイール・+/- で拡大縮小、0 で 100%、
 * F で幅に合わせる、C で間引きの切り替え、R で読み直し、Esc / Q で終わる。タイトルに 1 フレームの時間を出す。
 *
 * 既知の制限（段 2 以降で直す）: 脚注は縦長のページの底（200 万 pt 先）に置かれるので表示しない。縦組み・段組は横組み 1 段に
 * して組む。改ページで分かれたページは縦に積む。座標が大きいところ（数十万 pt）で float の精度が落ちる。
 */
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "md_convert.hpp"
#include "typeset/backend/raster.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

using namespace typeset;
using typeset::md::Value;

namespace {

constexpr float kTallPage = 2.0e6f;   // 縦長の 1 ページの高さ（pt）
constexpr float kBandPt = 1000.0f;    // 間引き用の帯の高さ（pt）

using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

void err(const std::string& s) { std::fprintf(stderr, "%s\n", s.c_str()); }

std::string pathString(const std::filesystem::path& p) {
#if defined(__cpp_char8_t)
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
#else
    return p.u8string();
#endif
}

const char* kUsage =
    "usage: md_viewer [options] input.md\n"
    "\n"
    "  --width PT            組む行長（pt。既定: 判型の版面幅）\n"
    "  --set KEY=VALUE       設定を 1 つ上書きする（front matter と同じキー。複数可）\n"
    "  --zoom Z              拡大率（1 = 96dpi 相当）\n"
    "  --no-cull             間引きなしで始める\n"
    "  --bench               窓を出さずに描画の時間を測る\n"
    "  --bench-only MODE     full（間引きなし）か cull（間引きあり）だけ測る（フォント側のキャッシュを持ち越さないため別のプロセスで）\n"
    "  --view WxH            --bench / --snapshot の画面の大きさ（ピクセル。既定 1280x900）\n"
    "  --snapshot PNG        窓を出さずに 1 画面を PNG にする\n"
    "  --scroll PT           --snapshot の表示位置（文書の上端からの pt）\n";

// ------------------------------------------------------------------------------
// 文書（縦長の 1 ページ）
// ------------------------------------------------------------------------------

struct Band {
    float top = 0.0f;         ///< 帯の上端（この帯の要素の上端はここ以上 top + kBandPt 未満）
    float maxBottom = 0.0f;   ///< 帯の要素の下端の最大
    dl::DisplayList list;
};

struct Document {
    std::string path;
    dl::DisplayList full;
    std::vector<Band> bands;
    float pageWidth = 0.0f;
    float contentHeight = 0.0f;
    size_t items = 0;
    size_t tailItems = 0;     ///< ページの底（脚注）にあって表示しない要素
    size_t pages = 0;         ///< 改ページで分かれた数（縦に積む）
    double convertMs = 0.0;
    double layoutMs = 0.0;
    double indexMs = 0.0;
};

dl::DisplayList single(const dl::Item& item) {
    dl::DisplayList l;
    l.items.push_back(item);
    return l;
}

Document loadDocument(const std::string& path, const Value& overrides, float widthPt) {
    Document doc;
    doc.path = path;
    std::string md;
    if (!md::readFileBytes(path, md)) throw std::runtime_error("cannot read " + path);
    const auto abs = std::filesystem::absolute(std::filesystem::u8path(path));

    auto t0 = Clock::now();
    md::Converter conv(md::Options{}, pathString(abs.parent_path()), overrides);
    conv.convert(md);
    doc.convertMs = msSince(t0);
    for (const std::string& w : conv.warnings()) err("md_viewer: warning: " + w);

    page::PageSequence seq = conv.pageSequence();
    if (seq.master.writingMode != WritingMode::HorizontalTb) {
        err("md_viewer: 縦組みはまだ扱わないので横組みで組みます");
        seq.master.writingMode = WritingMode::HorizontalTb;
    }
    if (seq.master.columns != 1) {
        err("md_viewer: 段組はまだ扱わないので 1 段で組みます");
        seq.master.columns = 1;
    }
    seq.master.header.reset();
    seq.master.footer.reset();
    if (widthPt > 0.0f) seq.master.size.w = widthPt + seq.master.margin.inner + seq.master.margin.outer;
    seq.master.size.h = kTallPage;

    t0 = Clock::now();
    std::vector<page::Page> pages = conv.layout(seq);
    doc.layoutMs = msSince(t0);
    if (pages.empty()) throw std::runtime_error("no page");
    doc.pageWidth = seq.master.size.w;
    doc.full.page = Size{seq.master.size.w, kTallPage};

    // 改ページで分かれたページは縦に積む（ページ k の原点を前のページの中身の下端に置く。間は上の余白になる）。
    // 要素の縦範囲から中身の高さと帯を作る（ページの底にある脚注は除く）
    t0 = Clock::now();
    float bottom = 0.0f;
    for (page::Page& pg : pages) {
        const float offset = bottom;
        float pageBottom = 0.0f;
        for (dl::Item& it : pg.dl.items) {
            Rect r = dl::bounds(single(it));
            ++doc.items;
            if (r.y > kTallPage * 0.5f) {
                ++doc.tailItems;
                continue;
            }
            r.y += offset;
            if (offset != 0.0f) {
                dl::Group g;
                g.xform = Matrix::translation(0.0f, offset);
                g.children.push_back(std::move(it));
                it = std::move(g);
            }
            pageBottom = std::max(pageBottom, r.bottom());
            const size_t bi = static_cast<size_t>(std::max(0.0f, r.y) / kBandPt);
            if (doc.bands.size() <= bi) {
                const size_t old = doc.bands.size();
                doc.bands.resize(bi + 1);
                for (size_t k = old; k < doc.bands.size(); ++k) doc.bands[k].top = static_cast<float>(k) * kBandPt;
            }
            Band& band = doc.bands[bi];
            band.list.items.push_back(it);
            band.maxBottom = std::max(band.maxBottom, r.bottom());
            doc.full.items.push_back(std::move(it));
        }
        bottom = std::max(bottom, pageBottom);
    }
    doc.pages = pages.size();
    for (Band& band : doc.bands) band.list.page = doc.full.page;
    doc.contentHeight = bottom + seq.master.margin.bottom;
    doc.indexMs = msSince(t0);
    return doc;
}

// ------------------------------------------------------------------------------
// 表示
// ------------------------------------------------------------------------------

struct View {
    int width = 1280;       ///< ピクセル
    int height = 900;
    float density = 1.0f;   ///< 高 DPI の倍率（SDL_GetWindowPixelDensity）
    float zoom = 1.0f;      ///< 1 = 96dpi 相当
    double scrollY = 0.0;   ///< 表示の上端（文書の pt）
    double scrollX = 0.0;
    bool cull = true;

    float scale() const { return zoom * density * 96.0f / 72.0f; }
    double maxScrollY(const Document& d) const {
        return std::max(0.0, static_cast<double>(d.contentHeight) - height / scale());
    }
    double maxScrollX(const Document& d) const {
        return std::max(0.0, static_cast<double>(d.pageWidth) - width / scale());
    }
    void clamp(const Document& d) {
        scrollY = std::clamp(scrollY, 0.0, maxScrollY(d));
        scrollX = std::clamp(scrollX, 0.0, maxScrollX(d));
    }
    /// ページ座標 → ピクセル。原点は整数ピクセルに丸める（グリフのマスクの位相をそろえる）
    Matrix toDevice(const Document& d) const {
        const float s = scale();
        Matrix m = Matrix::scaling(s, s);
        const float pageW = d.pageWidth * s;
        m.dx = pageW < width ? std::floor((width - pageW) * 0.5f) : -std::round(static_cast<float>(scrollX) * s);
        m.dy = -static_cast<float>(std::llround(scrollY * s));
        return m;
    }
};

struct FrameStats {
    double ms = 0.0;
    size_t bandsDrawn = 0;
};

FrameStats renderFrame(backend::RasterRenderer& r, const Document& d, const View& v, std::vector<uint32_t>& buf) {
    buf.assign(static_cast<size_t>(v.width) * v.height, 0xFFFFFFFFu);
    const Matrix m = v.toDevice(d);
    FrameStats st;
    const auto t0 = Clock::now();
    if (!v.cull) {
        r.render(d.full, buf.data(), v.width, v.height, v.width, m);
    } else {
        const double top = v.scrollY;
        const double bottom = v.scrollY + v.height / v.scale();
        for (const Band& b : d.bands) {
            if (b.list.items.empty() || b.top > bottom || b.maxBottom < top) continue;
            r.render(b.list, buf.data(), v.width, v.height, v.width, m);
            ++st.bandsDrawn;
        }
    }
    st.ms = msSince(t0);
    return st;
}

// ------------------------------------------------------------------------------
// 窓を出さずに測る
// ------------------------------------------------------------------------------

struct Series {
    double sum = 0.0, max = 0.0;
    int n = 0;
    void add(double v) {
        sum += v;
        max = std::max(max, v);
        ++n;
    }
    double avg() const { return n ? sum / n : 0.0; }
};

void bench(const Document& d, View v, const std::string& only) {
    std::vector<uint32_t> buf;
    const int kPositions = 20;
    auto positions = [&](const View& vv) {
        std::vector<double> ps;
        const double maxY = vv.maxScrollY(d);
        for (int i = 0; i < kPositions; ++i) ps.push_back(maxY * i / (kPositions - 1));
        return ps;
    };
    auto sweep = [&](backend::RasterRenderer& r, View vv) {
        Series s;
        for (double y : positions(vv)) {
            vv.scrollY = y;
            s.add(renderFrame(r, d, vv, buf).ms);
        }
        return s;
    };

    std::printf("view %dx%d px, zoom %.2f (%.1f px/pt)\n", v.width, v.height, v.zoom, v.scale());
    for (bool cull : {false, true}) {
        if ((only == "cull" && !cull) || (only == "full" && cull)) continue;
        v.cull = cull;
        v.scrollY = 0.0;
        std::printf("\n[%s]\n", cull ? "間引きあり（ビューワー側の 1000pt の帯）" : "間引きなし（全要素を走査）");
        {
            backend::RasterRenderer r;
            const double cold = renderFrame(r, d, v, buf).ms;
            const double warm = renderFrame(r, d, v, buf).ms;
            std::printf("  先頭の 1 画面: キャッシュ空 %.1f ms、温まった後 %.1f ms\n", cold, warm);
            const Series first = sweep(r, v);
            const Series second = sweep(r, v);
            std::printf("  %d か所を順に表示: 初回 平均 %.1f ms / 最大 %.1f ms、2 周目 平均 %.1f ms / 最大 %.1f ms\n", kPositions,
                        first.avg(), first.max, second.avg(), second.max);
            // 拡大率を変えた直後（そのキャッシュでは新しい倍率のマスクが無い）
            View z = v;
            z.zoom = v.zoom * 1.25f;
            z.scrollY = positions(z)[kPositions / 2];
            const double zCold = renderFrame(r, d, z, buf).ms;
            const double zWarm = renderFrame(r, d, z, buf).ms;
            std::printf("  拡大率 x1.25 に変えた直後の 1 画面: %.1f ms、2 回目 %.1f ms\n", zCold, zWarm);
        }
        if (!cull) {
            // 文書の外（何も見えない位置）を描く: 走査と画面外のグリフの費用だけ
            backend::RasterRenderer r;
            View o = v;
            o.scrollY = d.contentHeight + 10000.0;
            const double offCold = renderFrame(r, d, o, buf).ms;
            const double offWarm = renderFrame(r, d, o, buf).ms;
            std::printf("  何も見えない位置（全要素の走査だけ）: キャッシュ空 %.1f ms、2 回目 %.1f ms\n", offCold, offWarm);
        }
    }
}

// ------------------------------------------------------------------------------
// 窓
// ------------------------------------------------------------------------------

int runWindow(Document doc, View v, const Value& overrides, float widthPt) {
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
    SDL_Window* win = SDL_CreateWindow("md_viewer", 1000, 800, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) throw std::runtime_error(std::string("SDL_CreateWindow: ") + SDL_GetError());
    SDL_Renderer* ren = SDL_CreateRenderer(win, nullptr);
    if (!ren) throw std::runtime_error(std::string("SDL_CreateRenderer: ") + SDL_GetError());

    backend::RasterRenderer raster;
    std::vector<uint32_t> buf;
    SDL_Texture* tex = nullptr;
    int texW = 0, texH = 0;
    bool dirty = true;
    bool running = true;
    FrameStats last;
    double lastUpload = 0.0;

    auto updateSize = [&]() {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(win, &w, &h);
        v.width = std::max(1, w);
        v.height = std::max(1, h);
        v.density = SDL_GetWindowPixelDensity(win);
        if (v.density <= 0.0f) v.density = 1.0f;
        if (!tex || texW != v.width || texH != v.height) {
            if (tex) SDL_DestroyTexture(tex);
            tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, v.width, v.height);
            texW = v.width;
            texH = v.height;
        }
        v.clamp(doc);
        dirty = true;
    };
    auto setZoom = [&](float z, float anchorY) {
        // anchorY（ピクセル）の下にある文書の位置を保つ
        const double docY = v.scrollY + anchorY / v.scale();
        v.zoom = std::clamp(z, 0.1f, 8.0f);
        v.scrollY = docY - anchorY / v.scale();
        v.clamp(doc);
        dirty = true;
    };
    auto scrollBy = [&](double px) {
        v.scrollY += px / v.scale();
        v.clamp(doc);
        dirty = true;
    };
    updateSize();

    while (running) {
        SDL_Event e;
        const bool got = dirty ? SDL_PollEvent(&e) : SDL_WaitEvent(&e);
        if (got) {
            switch (e.type) {
            case SDL_EVENT_QUIT: running = false; break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: updateSize(); break;
            case SDL_EVENT_WINDOW_EXPOSED: dirty = true; break;
            case SDL_EVENT_MOUSE_WHEEL: {
                const bool ctrl = (SDL_GetModState() & SDL_KMOD_CTRL) != 0;
                if (ctrl) {
                    setZoom(v.zoom * std::pow(1.1f, e.wheel.y), e.wheel.mouse_y * v.density);
                } else {
                    scrollBy(-e.wheel.y * 120.0 * v.density);
                }
                break;
            }
            case SDL_EVENT_KEY_DOWN: {
                const SDL_Keycode k = e.key.key;
                const double page = v.height * 0.9;
                if (k == SDLK_ESCAPE || k == SDLK_Q) running = false;
                else if (k == SDLK_DOWN) scrollBy(60.0 * v.density);
                else if (k == SDLK_UP) scrollBy(-60.0 * v.density);
                else if (k == SDLK_PAGEDOWN || k == SDLK_SPACE) scrollBy(page);
                else if (k == SDLK_PAGEUP) scrollBy(-page);
                else if (k == SDLK_HOME) { v.scrollY = 0.0; dirty = true; }
                else if (k == SDLK_END) { v.scrollY = v.maxScrollY(doc); dirty = true; }
                else if (k == SDLK_EQUALS || k == SDLK_PLUS || k == SDLK_KP_PLUS) setZoom(v.zoom * 1.25f, 0.0f);
                else if (k == SDLK_MINUS || k == SDLK_KP_MINUS) setZoom(v.zoom / 1.25f, 0.0f);
                else if (k == SDLK_0 || k == SDLK_KP_0) setZoom(1.0f, 0.0f);
                else if (k == SDLK_F) setZoom(v.width / (doc.pageWidth * v.density * 96.0f / 72.0f), 0.0f);
                else if (k == SDLK_C) { v.cull = !v.cull; dirty = true; }
                else if (k == SDLK_R) {
                    try {
                        const double keep = v.scrollY;
                        doc = loadDocument(doc.path, overrides, widthPt);
                        raster.clearCache();
                        v.scrollY = keep;
                        v.clamp(doc);
                        dirty = true;
                    } catch (const std::exception& ex) {
                        err(std::string("md_viewer: ") + ex.what());
                    }
                }
                break;
            }
            default: break;
            }
            if (dirty) continue;   // たまったイベントを先に処理する
        }
        if (!dirty) continue;
        last = renderFrame(raster, doc, v, buf);
        const auto t0 = Clock::now();
        SDL_UpdateTexture(tex, nullptr, buf.data(), v.width * 4);
        SDL_RenderClear(ren);
        SDL_RenderTexture(ren, tex, nullptr, nullptr);
        SDL_RenderPresent(ren);
        lastUpload = msSince(t0);
        dirty = false;
        const std::string name = pathString(std::filesystem::u8path(doc.path).filename());
        const std::string cullText = v.cull ? "間引き " + std::to_string(last.bandsDrawn) + " 帯" : "間引きなし";
        char title[512];
        std::snprintf(title, sizeof(title), "md_viewer — %s — %.0f%% — 描画 %.1f ms＋転送 %.1f ms（%s）",
                      name.c_str(), v.zoom * 100.0f, last.ms, lastUpload,
                      cullText.c_str());
        SDL_SetWindowTitle(win, title);
    }
    if (tex) SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

int run(int argc, char** argv) {
    std::string input, snapshot;
    Value ov = Value::makeMap();
    float widthPt = 0.0f, zoom = 1.0f;
    double scroll = 0.0;
    bool doBench = false, cull = true;
    std::string benchOnly;
    int viewW = 1280, viewH = 900;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto need = [&](const char* name) -> std::string {
            if (i + 1 >= argc) throw std::runtime_error(std::string(name) + " needs a value");
            return argv[++i];
        };
        if (a == "-h" || a == "--help") {
            std::fputs(kUsage, stdout);
            return 0;
        } else if (a == "--width") {
            widthPt = static_cast<float>(std::atof(need("--width").c_str()));
        } else if (a == "--zoom") {
            zoom = static_cast<float>(std::atof(need("--zoom").c_str()));
        } else if (a == "--set") {
            const std::string kv = need("--set");
            const size_t eq = kv.find('=');
            if (eq == std::string::npos || eq == 0) throw std::runtime_error("--set needs KEY=VALUE: " + kv);
            ov.set(kv.substr(0, eq), md::parseYamlScalar(kv.substr(eq + 1)));
        } else if (a == "--no-cull") {
            cull = false;
        } else if (a == "--bench") {
            doBench = true;
        } else if (a == "--bench-only") {
            doBench = true;
            benchOnly = need("--bench-only");
        } else if (a == "--view") {
            const std::string s = need("--view");
            if (std::sscanf(s.c_str(), "%dx%d", &viewW, &viewH) != 2) throw std::runtime_error("--view needs WxH");
        } else if (a == "--snapshot") {
            snapshot = need("--snapshot");
        } else if (a == "--scroll") {
            scroll = std::atof(need("--scroll").c_str());
        } else if (!a.empty() && a[0] == '-') {
            throw std::runtime_error("unknown option: " + a);
        } else {
            input = a;
        }
    }
    if (input.empty()) {
        std::fputs(kUsage, stderr);
        return 2;
    }

    Document doc = loadDocument(input, ov, widthPt);
    std::printf("%s: 変換 %.0f ms、組版 %.0f ms、帯分け %.0f ms。要素 %zu、帯 %zu、%zu ページを積んだ中身の高さ %.0f pt、ページ幅 %.0f pt\n",
                input.c_str(), doc.convertMs, doc.layoutMs, doc.indexMs, doc.items, doc.bands.size(), doc.pages,
                doc.contentHeight, doc.pageWidth);
    if (doc.tailItems) std::printf("  ページの底の %zu 要素（脚注）は表示しません\n", doc.tailItems);

    View v;
    v.zoom = zoom;
    v.cull = cull;
    v.width = viewW;
    v.height = viewH;
    if (doBench) {
        bench(doc, v, benchOnly);
        return 0;
    }
    if (!snapshot.empty()) {
        v.scrollY = scroll;
        v.clamp(doc);
        backend::RasterRenderer r;
        std::vector<uint32_t> buf;
        const FrameStats st = renderFrame(r, doc, v, buf);
        backend::Bitmap bmp;
        bmp.width = v.width;
        bmp.height = v.height;
        bmp.argb = std::move(buf);
        if (!backend::savePng(bmp, snapshot)) throw std::runtime_error("cannot write " + snapshot);
        std::printf("%s: %.1f ms\n", snapshot.c_str(), st.ms);
        return 0;
    }
    return runWindow(std::move(doc), v, ov, widthPt);
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        err(std::string("md_viewer: ") + e.what());
        return 1;
    }
}
