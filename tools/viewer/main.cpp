/**
 * md_viewer — Markdown ビューワー（試作。ビューワー化検討.md §10 段 1・段 2）
 *
 * Markdown を連続モード（FlowLayouter::layoutContinuous。ページに分けず 1 本に組み、最上位のブロックごとに局所座標の
 * 表示リストで返す）で組み、SDL3 の窓に見えているブロックだけを RasterRenderer で描く。
 *
 *     md_viewer report.md                 # 窓で見る
 *     md_viewer big.md --bench            # 窓を出さずに測る
 *     md_viewer report.md --snapshot a.png --scroll 400
 *
 * 窓での操作: ホイール・↑↓・PageUp/PageDown・Home/End でスクロール、Ctrl+ホイール・+/- で拡大縮小、0 で 100%、
 * F で幅に合わせる、C で間引きの切り替え、R で読み直し、Esc / Q で終わる。タイトルに 1 フレームの時間を出す。
 *
 * 既知の制限: 縦組み・段組は横組み 1 段にして組む。窓の幅を変えても組み直さない（段 5）。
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

constexpr float kTallPage = 2.0e6f;   // 比べるための縦長の 1 ページの高さ（pt。--compare-layout）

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
    "  --notes MODE          脚注の置き方: end（文末注。既定）/ section（節末注）/ none（置かない）\n"
    "  --no-cull             間引きなしで始める\n"
    "  --compare-layout      縦長の 1 ページ（ページモード）で組む時間も測って比べる\n"
    "  --bench               窓を出さずに描画の時間を測る\n"
    "  --bench-only MODE     full（間引きなし）か cull（間引きあり）だけ測る（フォント側のキャッシュを持ち越さないため別のプロセスで）\n"
    "  --view WxH            --bench / --snapshot の画面の大きさ（ピクセル。既定 1280x900）\n"
    "  --snapshot PNG        窓を出さずに 1 画面を PNG にする\n"
    "  --scroll PT           --snapshot の表示位置（文書の上端からの pt）\n";

// ------------------------------------------------------------------------------
// 文書（連続モードのブロック列）
// ------------------------------------------------------------------------------

struct Block {
    double top = 0.0;         ///< 文書座標
    double inkTop = 0.0;      ///< 描くものの縦範囲（文書座標。回り込みの図などはブロックの外にはみ出す）
    double inkBottom = 0.0;
    dl::DisplayList list;     ///< ブロックの局所座標
};

struct Document {
    std::string path;
    std::vector<Block> blocks;
    float pageWidth = 0.0f;
    double contentHeight = 0.0;
    size_t items = 0;
    size_t notesBlocks = 0;
    double convertMs = 0.0;
    double layoutMs = 0.0;
    double tallLayoutMs = -1.0;   ///< --compare-layout のときの縦長 1 ページの組版時間
    double indexMs = 0.0;
};

struct LoadOptions {
    Value overrides = Value::makeMap();
    float widthPt = 0.0f;
    page::NotePlacement notes = page::NotePlacement::End;
    bool compareLayout = false;
};

Document loadDocument(const std::string& path, const LoadOptions& lo) {
    Document doc;
    doc.path = path;
    std::string md;
    if (!md::readFileBytes(path, md)) throw std::runtime_error("cannot read " + path);
    const auto abs = std::filesystem::absolute(std::filesystem::u8path(path));

    auto t0 = Clock::now();
    md::Converter conv(md::Options{}, pathString(abs.parent_path()), lo.overrides);
    conv.convert(md);
    doc.convertMs = msSince(t0);
    for (const std::string& w : conv.warnings()) err("md_viewer: warning: " + w);

    page::PageMaster master = conv.pageSequence().master;
    if (master.writingMode != WritingMode::HorizontalTb) err("md_viewer: 縦組みはまだ扱わないので横組みで組みます");
    if (master.columns != 1) err("md_viewer: 段組はまだ扱わないので 1 段で組みます");
    if (lo.widthPt > 0.0f) master.size.w = lo.widthPt + master.margin.inner + master.margin.outer;

    page::ContinuousOptions co;
    co.notes = lo.notes;
    t0 = Clock::now();
    page::ContinuousDocument cd = conv.layoutContinuous(master, co);
    doc.layoutMs = msSince(t0);
    doc.pageWidth = cd.pageSize.w;
    doc.contentHeight = cd.height;

    if (lo.compareLayout) {
        page::PageSequence seq = conv.pageSequence();
        seq.master = master;
        seq.master.writingMode = WritingMode::HorizontalTb;
        seq.master.columns = 1;
        seq.master.header.reset();
        seq.master.footer.reset();
        seq.master.size.h = kTallPage;
        t0 = Clock::now();
        const std::vector<page::Page> pages = conv.layout(seq);
        doc.tallLayoutMs = msSince(t0);
    }

    // ブロックごとに描くものの縦範囲を求める（間引きに使う）
    t0 = Clock::now();
    for (page::BlockResult& br : cd.blocks) {
        if (br.kind == page::BlockResult::Kind::Notes) ++doc.notesBlocks;
        if (br.dl.items.empty()) continue;
        Block b;
        b.top = br.top;
        const Rect r = dl::bounds(br.dl);
        b.inkTop = br.top + std::min(0.0f, r.y);
        b.inkBottom = br.top + std::max(br.height, r.bottom());
        doc.items += br.dl.items.size();
        b.list = std::move(br.dl);
        doc.blocks.push_back(std::move(b));
    }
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
        return std::max(0.0, d.contentHeight - height / scale());
    }
    double maxScrollX(const Document& d) const {
        return std::max(0.0, static_cast<double>(d.pageWidth) - width / scale());
    }
    void clamp(const Document& d) {
        scrollY = std::clamp(scrollY, 0.0, maxScrollY(d));
        scrollX = std::clamp(scrollX, 0.0, maxScrollX(d));
    }
    /// 文書の top にあるブロックの局所座標 → ピクセル。原点は整数ピクセルに丸める（グリフのマスクの位相をそろえる）。
    /// 文書の位置は double のまま引き算するので、長い文書の後ろでも精度が落ちない
    Matrix toDevice(const Document& d, double top) const {
        const float s = scale();
        Matrix m = Matrix::scaling(s, s);
        const float pageW = d.pageWidth * s;
        m.dx = pageW < width ? std::floor((width - pageW) * 0.5f) : -std::round(static_cast<float>(scrollX) * s);
        m.dy = static_cast<float>(std::llround(top * s) - std::llround(scrollY * s));
        return m;
    }
};

struct FrameStats {
    double ms = 0.0;
    size_t blocksDrawn = 0;
};

FrameStats renderFrame(backend::RasterRenderer& r, const Document& d, const View& v, std::vector<uint32_t>& buf) {
    buf.assign(static_cast<size_t>(v.width) * v.height, 0xFFFFFFFFu);
    FrameStats st;
    const auto t0 = Clock::now();
    const double top = v.scrollY;
    const double bottom = v.scrollY + v.height / v.scale();
    for (const Block& b : d.blocks) {
        if (v.cull && (b.inkTop > bottom || b.inkBottom < top)) continue;
        r.render(b.list, buf.data(), v.width, v.height, v.width, v.toDevice(d, b.top));
        ++st.blocksDrawn;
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
        std::printf("\n[%s]\n", cull ? "間引きあり（見えているブロックだけ）" : "間引きなし（全ブロックを描く）");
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

int runWindow(Document doc, View v, const LoadOptions& lo) {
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
                        doc = loadDocument(doc.path, lo);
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
        const std::string cullText = v.cull ? std::to_string(last.blocksDrawn) + " ブロック" : "間引きなし";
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
    LoadOptions lo;
    float zoom = 1.0f;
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
            lo.widthPt = static_cast<float>(std::atof(need("--width").c_str()));
        } else if (a == "--zoom") {
            zoom = static_cast<float>(std::atof(need("--zoom").c_str()));
        } else if (a == "--set") {
            const std::string kv = need("--set");
            const size_t eq = kv.find('=');
            if (eq == std::string::npos || eq == 0) throw std::runtime_error("--set needs KEY=VALUE: " + kv);
            lo.overrides.set(kv.substr(0, eq), md::parseYamlScalar(kv.substr(eq + 1)));
        } else if (a == "--notes") {
            const std::string m = need("--notes");
            if (m == "end") lo.notes = page::NotePlacement::End;
            else if (m == "section") lo.notes = page::NotePlacement::Section;
            else if (m == "none") lo.notes = page::NotePlacement::None;
            else throw std::runtime_error("--notes needs end, section or none");
        } else if (a == "--compare-layout") {
            lo.compareLayout = true;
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

    Document doc = loadDocument(input, lo);
    std::printf("%s: 変換 %.0f ms、組版（連続モード）%.0f ms、範囲 %.0f ms。要素 %zu、ブロック %zu（注のブロック %zu）、"
                "高さ %.0f pt、幅 %.0f pt\n",
                input.c_str(), doc.convertMs, doc.layoutMs, doc.indexMs, doc.items, doc.blocks.size(), doc.notesBlocks,
                doc.contentHeight, doc.pageWidth);
    if (doc.tallLayoutMs >= 0.0) std::printf("  比較: 縦長の 1 ページ（ページモード）で組むと %.0f ms\n", doc.tallLayoutMs);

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
    return runWindow(std::move(doc), v, lo);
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
