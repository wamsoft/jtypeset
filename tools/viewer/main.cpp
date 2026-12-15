/**
 * md_viewer — Markdown ビューワー（試作。ビューワー化検討.md §10 段 1〜4）
 *
 * Markdown を連続モード（FlowLayouter::layoutContinuous）で組み、view::DocumentIndex（ブロックの二分探索＋
 * ブロック内の帯）で見えている要素だけを引いて描く。窓では横幅いっぱい × 512px の帯のタイルを持ち、
 * ワーカースレッド 1 本で見えているタイルとその上下を描いておく（主スレッドは貼るだけ）。
 *
 *     md_viewer report.md                 # 窓で見る
 *     md_viewer big.md --bench            # 窓を出さずに測る
 *     md_viewer report.md --snapshot a.png --scroll 400
 *
 * 窓での操作:
 *  - ホイール・↑↓・PageUp/PageDown・Home/End でスクロール、Shift+ホイール・←→ で横スクロール（文書が窓より広いとき）
 *  - Ctrl+ホイール・+/- で拡大縮小（画として拡大。組み直さない）、0 で 100%、F で幅に合わせる
 *  - リンクをクリックで開く（文書内・脚注は飛ぶ。Backspace / Alt+← で戻る）。ドラッグで選択、Ctrl+C で写す、Ctrl+A で全選択
 *  - Ctrl+F で検索（打つと当たりを強調。Enter / F3 で次、Shift+Enter / Shift+F3 で前、Esc で閉じる）
 *  - W で窓の幅に組み直す、R で読み直す（どちらも見ている行を保つ）、T でタイルの切り替え、Esc / Q で終わる
 * タイトルに 1 フレームの時間を出す。
 *
 * 既知の制限: 縦組み・段組は横組み 1 段にして組む。窓の幅を変えても自動では組み直さない（段 5）。
 */
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "md_convert.hpp"
#include "typeset/backend/raster.hpp"
#include "typeset/text/utf.hpp"
#include "typeset/view/document_text.hpp"
#include "typeset/view/document_view.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

using namespace typeset;
using typeset::md::Value;

namespace {

constexpr float kTallPage = 2.0e6f;   // 比べるための縦長の 1 ページの高さ（pt。--compare-layout）
constexpr int kTileH = 512;           // タイルの高さ（デバイス px）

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

int64_t floorDiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

const char* kUsage =
    "usage: md_viewer [options] input.md\n"
    "\n"
    "  --width PT            組む行長（pt。既定: 判型の版面幅）\n"
    "  --set KEY=VALUE       設定を 1 つ上書きする（front matter と同じキー。複数可）\n"
    "  --zoom Z              拡大率（1 = 96dpi 相当）\n"
    "  --find TEXT           検索して当たりを強調する（--snapshot では最初の当たりへスクロール）\n"
    "  --goto NAME           文書内リンクの名前（見出しの slug・ラベル）の位置を表示する（--snapshot）\n"
    "  --notes MODE          脚注の置き方: end（文末注。既定）/ section（節末注）/ none（置かない）\n"
    "  --no-tiles            タイルを使わず毎回描く\n"
    "  --compare-layout      縦長の 1 ページ（ページモード）で組む時間も測って比べる\n"
    "  --bench               窓を出さずに描画の時間を測る\n"
    "  --view WxH            --bench / --snapshot の画面の大きさ（ピクセル。既定 1280x900）\n"
    "  --snapshot PNG        窓を出さずに 1 画面を PNG にする\n"
    "  --scroll PT           --snapshot の表示位置（文書の上端からの pt）\n";

// ------------------------------------------------------------------------------
// 文書
// ------------------------------------------------------------------------------

/// 組んだ文書と索引（索引は doc を指すので動かさない。shared_ptr で持つ）
struct ViewDoc {
    page::ContinuousDocument doc;
    view::DocumentIndex index;
};

struct Document {
    std::string path;
    std::shared_ptr<const ViewDoc> view;
    float pageWidth = 0.0f;
    double contentHeight = 0.0;
    size_t items = 0;
    size_t blocks = 0;
    size_t notesBlocks = 0;
    double convertMs = 0.0;
    double layoutMs = 0.0;
    double tallLayoutMs = -1.0;   ///< --compare-layout のときの縦長 1 ページの組版時間
    double indexMs = 0.0;
};

struct LoadOptions {
    Value overrides = Value::makeMap();
    float widthPt = 0.0f;
    float pageWidthPt = 0.0f;   ///< 判型の幅を置き換える（W: 窓の幅に組み直す）
    page::NotePlacement notes = page::NotePlacement::End;
    bool compareLayout = false;
};

Document loadDocument(const std::string& path, const LoadOptions& lo) {
    Document d;
    d.path = path;
    std::string md;
    if (!md::readFileBytes(path, md)) throw std::runtime_error("cannot read " + path);
    const auto abs = std::filesystem::absolute(std::filesystem::u8path(path));

    auto t0 = Clock::now();
    md::Converter conv(md::Options{}, pathString(abs.parent_path()), lo.overrides);
    conv.convert(md);
    d.convertMs = msSince(t0);
    for (const std::string& w : conv.warnings()) err("md_viewer: warning: " + w);

    page::PageMaster master = conv.pageSequence().master;
    if (master.writingMode != WritingMode::HorizontalTb) err("md_viewer: 縦組みはまだ扱わないので横組みで組みます");
    if (master.columns != 1) err("md_viewer: 段組はまだ扱わないので 1 段で組みます");
    if (lo.widthPt > 0.0f) master.size.w = lo.widthPt + master.margin.inner + master.margin.outer;
    if (lo.pageWidthPt > 0.0f) {
        // 余白が幅の 1/4 を越えないように縮める（狭い窓）
        const float side = master.margin.inner + master.margin.outer;
        const float maxSide = lo.pageWidthPt * 0.25f;
        if (side > maxSide && side > 0.0f) {
            master.margin.inner *= maxSide / side;
            master.margin.outer *= maxSide / side;
        }
        master.size.w = lo.pageWidthPt;
    }

    page::ContinuousOptions co;
    co.notes = lo.notes;
    auto vd = std::make_shared<ViewDoc>();
    t0 = Clock::now();
    vd->doc = conv.layoutContinuous(master, co);
    d.layoutMs = msSince(t0);
    d.pageWidth = vd->doc.pageSize.w;
    d.contentHeight = vd->doc.height;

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
        d.tallLayoutMs = msSince(t0);
    }

    t0 = Clock::now();
    vd->index = view::DocumentIndex(vd->doc);
    d.indexMs = msSince(t0);
    for (const page::BlockResult& b : vd->doc.blocks) {
        d.items += b.dl.items.size();
        if (b.kind == page::BlockResult::Kind::Notes) ++d.notesBlocks;
    }
    d.blocks = vd->doc.blocks.size();
    d.view = std::move(vd);
    return d;
}

// ------------------------------------------------------------------------------
// 表示の位置
// ------------------------------------------------------------------------------

struct View {
    int width = 1280;       ///< ピクセル
    int height = 900;
    float density = 1.0f;   ///< 高 DPI の倍率（SDL_GetWindowPixelDensity）
    float zoom = 1.0f;      ///< 1 = 96dpi 相当（画として拡大。組み直さない）
    double scrollY = 0.0;   ///< 表示の上端（文書の pt）
    double scrollX = 0.0;   ///< 表示の左端（文書の pt。文書が窓より広いときだけ）
    bool tiles = true;

    float scale() const { return zoom * density * 96.0f / 72.0f; }
    double maxScrollY(const Document& d) const { return std::max(0.0, d.contentHeight - height / scale()); }
    double maxScrollX(const Document& d) const {
        return std::max(0.0, static_cast<double>(d.pageWidth) - width / scale());
    }
    void clamp(const Document& d) {
        scrollY = std::clamp(scrollY, 0.0, maxScrollY(d));
        scrollX = std::clamp(scrollX, 0.0, maxScrollX(d));
    }
    /// 画面の上端の文書のデバイス行（整数ピクセル単位でスクロールする）
    int64_t devTop() const { return std::llround(scrollY * scale()); }
    /// 文書の左端のピクセル位置（窓より狭ければ中央に置く）
    float dx(const Document& d) const {
        const float s = scale();
        const float pageW = d.pageWidth * s;
        return pageW < width ? std::floor((width - pageW) * 0.5f) : -std::round(static_cast<float>(scrollX) * s);
    }
};

struct FrameStats {
    double ms = 0.0;
    size_t blocks = 0;
    size_t items = 0;
    int tilesWaited = 0;     ///< 描き上がるのを待ったタイル（見えているのにまだ無かった）
};

/// タイルを使わずに 1 画面を描く
FrameStats renderDirect(backend::RasterRenderer& r, const Document& d, const View& v, std::vector<uint32_t>& buf) {
    buf.assign(static_cast<size_t>(v.width) * v.height, 0xFFFFFFFFu);
    FrameStats st;
    const auto t0 = Clock::now();
    view::RenderStats rs;
    view::renderRows(r, d.view->index, v.scale(), v.dx(d), v.devTop(), buf.data(), v.width, v.height, v.width, &rs);
    st.ms = msSince(t0);
    st.blocks = rs.blocks;
    st.items = rs.items;
    return st;
}

// ------------------------------------------------------------------------------
// タイル（横幅いっぱい × 512px の帯）とワーカースレッド
// ------------------------------------------------------------------------------

class TileCache {
public:
    TileCache() : worker_([this] { loop(); }) {}
    ~TileCache() {
        {
            std::lock_guard<std::mutex> lk(m_);
            quit_ = true;
        }
        cv_.notify_all();
        worker_.join();
    }

    /// 文書・幅・倍率・横位置が変わったらタイルを捨てる（文書が変わったらグリフのキャッシュも）
    void setParams(std::shared_ptr<const ViewDoc> doc, int width, float scale, float dx) {
        std::lock_guard<std::mutex> lk(m_);
        if (doc != params_.doc) clearRenderer_ = true;
        if (doc == params_.doc && width == params_.width && scale == params_.scale && dx == params_.dx) return;
        params_ = Params{params_.gen + 1, std::move(doc), width, scale, dx};
        tiles_.clear();
        queue_.clear();
    }

    /// 画面（文書のデバイス行 devTop から height 行）を buf に組み立てる。見えているタイルが無ければ描き上がるまで待つ。
    /// prefetch なら上下 2 枚ずつを先に描かせる
    FrameStats compose(int64_t devTop, int height, std::vector<uint32_t>& buf, bool prefetch = true) {
        const auto t0 = Clock::now();
        FrameStats st;
        std::unique_lock<std::mutex> lk(m_);
        const int width = params_.width;
        buf.assign(static_cast<size_t>(width) * height, 0xFFFFFFFFu);
        const int64_t n0 = floorDiv(devTop, kTileH), n1 = floorDiv(devTop + height - 1, kTileH);
        // 見えているタイルを先頭に（近い順）
        for (int64_t n = n1; n >= n0; --n) {
            if (request(n, true)) ++st.tilesWaited;
        }
        cv_.notify_all();
        doneCv_.wait(lk, [&] {
            for (int64_t n = n0; n <= n1; ++n) {
                auto it = tiles_.find(n);
                if (it != tiles_.end() && !it->second.ready) return false;
            }
            return true;
        });
        for (int64_t n = n0; n <= n1; ++n) {
            auto it = tiles_.find(n);
            if (it == tiles_.end()) continue;   // 文書の外
            const Tile& t = it->second;
            for (int y = 0; y < kTileH; ++y) {
                const int64_t row = n * kTileH + y - devTop;
                if (row < 0 || row >= height) continue;
                std::copy_n(t.px.begin() + static_cast<ptrdiff_t>(y) * width, width,
                            buf.begin() + static_cast<ptrdiff_t>(row) * width);
            }
            st.blocks += t.stats.blocks;
            st.items += t.stats.items;
        }
        if (prefetch) {
            for (int64_t k = 1; k <= 2; ++k) {
                request(n1 + k, false);
                request(n0 - k, false);
            }
            cv_.notify_all();
        }
        // 遠いタイルを捨てる
        for (auto it = tiles_.begin(); it != tiles_.end();) {
            if (it->second.ready && (it->first < n0 - 4 || it->first > n1 + 4)) it = tiles_.erase(it);
            else ++it;
        }
        st.ms = msSince(t0);
        return st;
    }

private:
    struct Params {
        uint64_t gen = 0;
        std::shared_ptr<const ViewDoc> doc;
        int width = 0;
        float scale = 1.0f;
        float dx = 0.0f;
    };
    struct Tile {
        bool ready = false;
        std::vector<uint32_t> px;
        view::RenderStats stats;
    };

    /// m_ を持って呼ぶ。まだ無いタイルを描く列に入れる（urgent なら先頭へ）。入れたら true
    bool request(int64_t n, bool urgent) {
        if (!params_.doc || n < 0 || static_cast<double>(n) * kTileH > params_.doc->doc.height * params_.scale) {
            return false;
        }
        auto it = tiles_.find(n);
        if (it != tiles_.end()) {
            if (urgent && !it->second.ready) {
                // 先描きの列にあるものを先頭へ
                auto q = std::find(queue_.begin(), queue_.end(), n);
                if (q != queue_.end()) {
                    queue_.erase(q);
                    queue_.push_front(n);
                    return true;
                }
            }
            return false;
        }
        tiles_[n] = Tile{};
        if (urgent) queue_.push_front(n);
        else queue_.push_back(n);
        return urgent;
    }

    void loop() {
        backend::RasterRenderer renderer;
        std::unique_lock<std::mutex> lk(m_);
        while (true) {
            cv_.wait(lk, [&] { return quit_ || !queue_.empty(); });
            if (quit_) return;
            const int64_t n = queue_.front();
            queue_.pop_front();
            const Params p = params_;
            if (clearRenderer_) {
                renderer.clearCache();
                clearRenderer_ = false;
            }
            lk.unlock();
            Tile t;
            t.px.assign(static_cast<size_t>(p.width) * kTileH, 0xFFFFFFFFu);
            view::renderRows(renderer, p.doc->index, p.scale, p.dx, n * kTileH, t.px.data(), p.width, kTileH, p.width,
                             &t.stats);
            t.ready = true;
            lk.lock();
            if (p.gen == params_.gen) {
                auto it = tiles_.find(n);
                if (it != tiles_.end()) it->second = std::move(t);
            }
            doneCv_.notify_all();
        }
    }

    std::mutex m_;
    std::condition_variable cv_;       ///< ワーカーを起こす
    std::condition_variable doneCv_;   ///< タイルが描き上がった
    Params params_;
    std::map<int64_t, Tile> tiles_;    ///< ready でないものは描く列にある
    std::deque<int64_t> queue_;
    bool quit_ = false;
    bool clearRenderer_ = false;
    std::thread worker_;
};

// ------------------------------------------------------------------------------
// 窓を出さずに測る
// ------------------------------------------------------------------------------

struct Series {
    double sum = 0.0, max = 0.0;
    int n = 0, over = 0;
    void add(double v, double limit = 16.0) {
        sum += v;
        max = std::max(max, v);
        ++n;
        if (v >= limit) ++over;
    }
    double avg() const { return n ? sum / n : 0.0; }
};

void bench(const Document& d, View v) {
    std::vector<uint32_t> buf;
    const int kPositions = 20;
    auto positions = [&](const View& vv) {
        std::vector<double> ps;
        const double maxY = vv.maxScrollY(d);
        for (int i = 0; i < kPositions; ++i) ps.push_back(maxY * i / (kPositions - 1));
        return ps;
    };
    std::printf("view %dx%d px, zoom %.2f (%.2f px/pt)\n", v.width, v.height, v.zoom, v.scale());

    // 1) タイル無し: 1 画面を索引で間引いて描く
    {
        backend::RasterRenderer r;
        std::printf("\n[タイル無し（索引で間引いて 1 画面を描く）]\n");
        View a = v;
        const double cold = renderDirect(r, d, a, buf).ms;
        const double warm = renderDirect(r, d, a, buf).ms;
        std::printf("  先頭の 1 画面: キャッシュ空 %.1f ms、温まった後 %.1f ms\n", cold, warm);
        Series first, second;
        size_t maxItems = 0;
        for (int pass = 0; pass < 2; ++pass) {
            for (double y : positions(a)) {
                a.scrollY = y;
                const FrameStats st = renderDirect(r, d, a, buf);
                (pass ? second : first).add(st.ms);
                maxItems = std::max(maxItems, st.items);
            }
        }
        std::printf("  %d か所: 初回 平均 %.1f ms / 最大 %.1f ms（16ms 以上 %d 回）、2 周目 平均 %.1f ms / 最大 %.1f ms。"
                    "1 画面の要素は最大 %zu\n",
                    kPositions, first.avg(), first.max, first.over, second.avg(), second.max, maxItems);
        View z = a;
        z.zoom = v.zoom * 1.25f;
        z.scrollY = positions(z)[kPositions / 2];
        const double zCold = renderDirect(r, d, z, buf).ms;
        const double zWarm = renderDirect(r, d, z, buf).ms;
        std::printf("  拡大率 x1.25 に変えた直後の 1 画面: %.1f ms、2 回目 %.1f ms\n", zCold, zWarm);
    }

    // やりとり: 検索（文書全体）・点から文字・リンク・位置の控え
    {
        const page::ContinuousDocument& doc = d.view->doc;
        auto t0 = Clock::now();
        const auto hits = view::findText(doc, u"組版");
        const double findMs = msSince(t0);
        t0 = Clock::now();
        const auto hits2 = view::findText(doc, u"typeset");
        const double find2Ms = msSince(t0);
        Series hit, link, anchor;
        for (int i = 0; i < 200; ++i) {
            const Point p{static_cast<Pt>(d.pageWidth * (0.1 + 0.8 * (i % 7) / 6.0)),
                          static_cast<Pt>(d.contentHeight * i / 199.0)};
            t0 = Clock::now();
            (void)view::hitText(doc, p);
            hit.add(msSince(t0));
            t0 = Clock::now();
            (void)view::linkAt(doc, p);
            link.add(msSince(t0));
            t0 = Clock::now();
            const view::ScrollAnchor a = view::scrollAnchorAt(doc, p.y);
            (void)view::resolveScrollAnchor(doc, a);
            anchor.add(msSince(t0));
        }
        t0 = Clock::now();
        const std::u16string all = view::selectedText(doc, view::documentStart(doc), view::documentEnd(doc));
        const double copyMs = msSince(t0);
        std::printf("\n[やりとり]\n  検索「組版」%zu 件 %.1f ms、「typeset」%zu 件 %.1f ms。全選択のコピー %zu 文字 %.1f ms\n"
                    "  点から文字 平均 %.3f ms / 最大 %.2f ms、リンクの当たり 平均 %.3f ms / 最大 %.2f ms、"
                    "位置の控えと戻し 平均 %.3f ms / 最大 %.2f ms（200 点）\n",
                    hits.size(), findMs, hits2.size(), find2Ms, all.size(), copyMs, hit.avg(), hit.max, link.avg(),
                    link.max, anchor.avg(), anchor.max);
    }

    // 2) タイル: 文書を上から下まで一定の速さでスクロールする（60fps の間隔で。先描きは裏で進む）
    for (int step : {120, 600}) {
        TileCache tiles;
        tiles.setParams(d.view, v.width, v.scale(), v.dx(d));
        const int64_t maxTop = std::llround(v.maxScrollY(d) * v.scale());
        Series frames;
        int waited = 0, framesWaited = 0;
        const auto start = Clock::now();
        for (int64_t top = 0; top <= maxTop; top += step) {
            const auto f0 = Clock::now();
            const FrameStats st = tiles.compose(top, v.height, buf);
            frames.add(st.ms);
            waited += st.tilesWaited;
            framesWaited += st.tilesWaited > 0;
            const double rest = 16.67 - msSince(f0);
            if (rest > 0) std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(rest));
        }
        std::printf("\n[タイル（%dpx の帯、ワーカー 1 本で上下 2 枚を先描き）: 1 フレーム %dpx ずつ %d フレーム、%.1f 秒]\n",
                    kTileH, step, frames.n, msSince(start) / 1000.0);
        std::printf("  1 フレームの組み立て: 平均 %.2f ms / 最大 %.1f ms（16ms 以上 %d 回）。"
                    "描き上がりを待ったフレーム %d、タイル %d 枚\n",
                    frames.avg(), frames.max, frames.over, framesWaited, waited);
    }
}

// ------------------------------------------------------------------------------
// 選択・検索の強調
// ------------------------------------------------------------------------------

/// 文書座標の矩形を画面に掛け合わせる（乗算。タイルは汚さない）
void tint(std::vector<uint32_t>& buf, const View& v, const Document& d, const Rect& r, uint32_t rgb) {
    const float s = v.scale();
    const double dy = static_cast<double>(v.devTop());
    const int x0 = std::max(0, static_cast<int>(std::floor(v.dx(d) + r.x * s)));
    const int x1 = std::min(v.width, static_cast<int>(std::ceil(v.dx(d) + r.right() * s)));
    const int y0 = std::max(0, static_cast<int>(std::floor(r.y * s - dy)));
    const int y1 = std::min(v.height, static_cast<int>(std::ceil(r.bottom() * s - dy)));
    const uint32_t cr = (rgb >> 16) & 0xFF, cg = (rgb >> 8) & 0xFF, cb = rgb & 0xFF;
    for (int y = y0; y < y1; ++y) {
        uint32_t* row = buf.data() + static_cast<size_t>(y) * v.width;
        for (int x = x0; x < x1; ++x) {
            const uint32_t p = row[x];
            const uint32_t r8 = ((p >> 16) & 0xFF) * cr / 255, g8 = ((p >> 8) & 0xFF) * cg / 255, b8 = (p & 0xFF) * cb / 255;
            row[x] = 0xFF000000u | (r8 << 16) | (g8 << 8) | b8;
        }
    }
}

/// 選択範囲と検索の当たり
struct Marks {
    std::optional<view::TextPos> selA, selB;
    std::u16string query;
    std::vector<view::TextRange> hits;
    size_t current = 0;

    bool hasSelection() const { return selA && selB && *selA != *selB; }
    void clear() {
        selA.reset();
        selB.reset();
        hits.clear();
        current = 0;
    }
};

void drawMarks(std::vector<uint32_t>& buf, const View& v, const Document& d, const Marks& m) {
    const page::ContinuousDocument& doc = d.view->doc;
    const double y0 = v.scrollY, y1 = v.scrollY + v.height / v.scale();
    std::vector<Rect> rects;
    if (!m.hits.empty()) {
        // 見えているブロックの当たりだけ（当たりは文書の順に並ぶ）
        const size_t b0 = view::blockAt(doc, y0), b1 = view::blockAt(doc, y1);
        auto it = std::lower_bound(m.hits.begin(), m.hits.end(), b0,
                                   [](const view::TextRange& h, size_t b) { return h.start.block < b; });
        for (; it != m.hits.end() && it->start.block <= b1; ++it) {
            const bool cur = static_cast<size_t>(it - m.hits.begin()) == m.current;
            view::selectionRects(doc, it->start, it->end, y0, y1, rects);
            for (const Rect& r : rects) tint(buf, v, d, r, cur ? 0xFF9632u : 0xFFE45Cu);
        }
    }
    if (m.hasSelection()) {
        view::selectionRects(doc, *m.selA, *m.selB, y0, y1, rects);
        for (const Rect& r : rects) tint(buf, v, d, r, 0xA8C8FFu);
    }
}

/// 検索の当たり current が見えるようにスクロールする（見えていれば動かさない）
void revealHit(View& v, const Document& d, const Marks& m) {
    if (m.hits.empty()) return;
    std::vector<Rect> rects;
    view::selectionRects(d.view->doc, m.hits[m.current].start, m.hits[m.current].end, 0.0, d.contentHeight, rects);
    if (rects.empty()) return;
    const double top = rects.front().y, bottom = rects.back().bottom();
    const double h = v.height / v.scale();
    if (top < v.scrollY || bottom > v.scrollY + h) v.scrollY = top - h * 0.3;
    v.clamp(d);
}

// ------------------------------------------------------------------------------
// 窓
// ------------------------------------------------------------------------------

int runWindow(Document doc, View v, LoadOptions lo, Marks marks) {
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
    SDL_Window* win = SDL_CreateWindow("md_viewer", 1000, 800, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) throw std::runtime_error(std::string("SDL_CreateWindow: ") + SDL_GetError());
    SDL_Renderer* ren = SDL_CreateRenderer(win, nullptr);
    if (!ren) throw std::runtime_error(std::string("SDL_CreateRenderer: ") + SDL_GetError());
    SDL_Cursor* hand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
    SDL_Cursor* ibeam = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    SDL_SetCursor(ibeam);

    backend::RasterRenderer raster;   // タイルを使わないとき
    TileCache tiles;
    std::vector<uint32_t> buf;
    SDL_Texture* tex = nullptr;
    int texW = 0, texH = 0;
    bool dirty = true;
    bool running = true;
    FrameStats last;
    double lastUpload = 0.0;
    std::string hoverHref;           // マウスの下のリンク
    std::vector<double> history;     // 文書内リンクで飛ぶ前の位置（戻る用）
    bool searching = false;          // 検索の文字を打っている
    bool dragging = false;
    float downX = 0.0f, downY = 0.0f;   // ボタンを押した位置（ピクセル）
    std::string downHref;            // 押した所のリンク（動かさずに離したら開く）

    auto toDoc = [&](float px, float py) {
        return Point{(px - v.dx(doc)) / v.scale(),
                     static_cast<Pt>((static_cast<double>(v.devTop()) + py) / v.scale())};
    };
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
    auto setZoom = [&](float z, float anchorX, float anchorY) {
        // アンカー（ピクセル）の下にある文書の位置を保つ
        const double docY = v.scrollY + anchorY / v.scale();
        const double docX = (anchorX - v.dx(doc)) / v.scale();
        v.zoom = std::clamp(z, 0.1f, 8.0f);
        v.scrollY = docY - anchorY / v.scale();
        v.scrollX = docX - anchorX / v.scale();
        v.clamp(doc);
        dirty = true;
    };
    auto scrollBy = [&](double px, double pxX = 0.0) {
        v.scrollY += px / v.scale();
        v.scrollX += pxX / v.scale();
        v.clamp(doc);
        dirty = true;
    };
    auto runSearch = [&](bool keepCurrent) {
        const view::TextPos from = keepCurrent && !marks.hits.empty() ? marks.hits[marks.current].start
                                                                     : view::TextPos{view::blockAt(doc.view->doc, v.scrollY), 0, 0};
        marks.hits = view::findText(doc.view->doc, marks.query);
        marks.current = 0;
        // 表示の位置（または今の当たり）以降で最初の当たり
        for (size_t i = 0; i < marks.hits.size(); ++i) {
            if (!(marks.hits[i].start < from)) {
                marks.current = i;
                break;
            }
        }
        revealHit(v, doc, marks);
        dirty = true;
    };
    // 組み直し・読み直し（見ている行を保つ。選択は捨て、検索はやり直す）
    auto relayout = [&](const LoadOptions& next) {
        try {
            const view::ScrollAnchor keep = view::scrollAnchorAt(doc.view->doc, v.scrollY);
            Document nd = loadDocument(doc.path, next);
            lo = next;
            doc = std::move(nd);
            raster.clearCache();
            if (const auto y = view::resolveScrollAnchor(doc.view->doc, keep)) v.scrollY = *y;
            v.clamp(doc);
            marks.selA.reset();
            marks.selB.reset();
            history.clear();
            if (!marks.query.empty()) runSearch(false);
            dirty = true;
        } catch (const std::exception& ex) {
            err(std::string("md_viewer: ") + ex.what());
        }
    };
    auto openLink = [&](const std::string& href) {
        if (!href.empty() && href[0] == '#') {
            if (const auto y = view::anchorPosition(doc.view->doc, href)) {
                history.push_back(v.scrollY);
                v.scrollY = *y - 12.0;
                v.clamp(doc);
                dirty = true;
            } else {
                err("md_viewer: 文書内に無いリンク先: " + href);
            }
        } else if (!href.empty()) {
            SDL_OpenURL(href.c_str());
        }
    };
    auto copySelection = [&]() {
        if (!marks.hasSelection()) return;
        const std::u16string t = view::selectedText(doc.view->doc, *marks.selA, *marks.selB);
        SDL_SetClipboardText(text::utf16ToUtf8(t).c_str());
    };
    updateSize();
    if (!marks.query.empty()) runSearch(false);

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
                const SDL_Keymod mod = SDL_GetModState();
                if (mod & SDL_KMOD_CTRL) {
                    setZoom(v.zoom * std::pow(1.1f, e.wheel.y), e.wheel.mouse_x * v.density,
                            e.wheel.mouse_y * v.density);
                } else if (mod & SDL_KMOD_SHIFT) {
                    scrollBy(0.0, -e.wheel.y * 120.0 * v.density);
                } else {
                    scrollBy(-e.wheel.y * 120.0 * v.density, e.wheel.x * 120.0 * v.density);
                }
                if (dragging) {
                    float mx = 0.0f, my = 0.0f;
                    SDL_GetMouseState(&mx, &my);
                    if (const auto p = view::hitText(doc.view->doc, toDoc(mx * v.density, my * v.density))) marks.selB = p;
                }
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                if (e.button.button != SDL_BUTTON_LEFT) break;
                downX = e.button.x * v.density;
                downY = e.button.y * v.density;
                const Point p = toDoc(downX, downY);
                const auto link = view::linkAt(doc.view->doc, p);
                downHref = link ? link->href : std::string();
                const SDL_Keymod mod = SDL_GetModState();
                const auto pos = view::hitText(doc.view->doc, p);
                if ((mod & SDL_KMOD_SHIFT) && marks.selA) {
                    marks.selB = pos;   // Shift+クリックで選択を広げる
                } else {
                    marks.selA = pos;
                    marks.selB = pos;
                }
                dragging = true;
                dirty = true;
                break;
            }
            case SDL_EVENT_MOUSE_MOTION: {
                const float mx = e.motion.x * v.density, my = e.motion.y * v.density;
                const Point p = toDoc(mx, my);
                if (dragging) {
                    if (const auto pos = view::hitText(doc.view->doc, p)) marks.selB = pos;
                    // 窓の上下の端より外へ引いたらスクロールする
                    if (my < 0.0f) scrollBy(my);
                    else if (my > v.height) scrollBy(my - v.height);
                    dirty = true;
                } else {
                    const auto link = view::linkAt(doc.view->doc, p);
                    const std::string href = link ? link->href : std::string();
                    if (href != hoverHref) {
                        hoverHref = href;
                        SDL_SetCursor(href.empty() ? ibeam : hand);
                        dirty = true;   // タイトルを変える
                    }
                }
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                if (e.button.button != SDL_BUTTON_LEFT || !dragging) break;
                dragging = false;
                const float ux = e.button.x * v.density, uy = e.button.y * v.density;
                const bool moved = std::hypot(ux - downX, uy - downY) > 4.0f * v.density;
                if (!moved && !downHref.empty()) {
                    marks.selA.reset();
                    marks.selB.reset();
                    openLink(downHref);
                }
                dirty = true;
                break;
            }
            case SDL_EVENT_TEXT_INPUT: {
                if (!searching) break;
                marks.query += text::utf8ToUtf16(e.text.text);
                runSearch(false);
                break;
            }
            case SDL_EVENT_KEY_DOWN: {
                const SDL_Keycode k = e.key.key;
                const SDL_Keymod mod = e.key.mod;
                const bool ctrl = (mod & SDL_KMOD_CTRL) != 0, shift = (mod & SDL_KMOD_SHIFT) != 0;
                const double page = v.height * 0.9;
                auto step = [&](bool back) {
                    if (marks.hits.empty()) return;
                    const size_t n = marks.hits.size();
                    marks.current = back ? (marks.current + n - 1) % n : (marks.current + 1) % n;
                    revealHit(v, doc, marks);
                    dirty = true;
                };
                if (searching) {
                    // 検索の文字を打っている間はスクロールのキーより先に
                    if (k == SDLK_ESCAPE) {
                        searching = false;
                        SDL_StopTextInput(win);
                        marks.query.clear();
                        marks.hits.clear();
                        dirty = true;
                        break;
                    }
                    if (k == SDLK_RETURN || k == SDLK_KP_ENTER) { step(shift); break; }
                    if (k == SDLK_BACKSPACE) {
                        if (!marks.query.empty()) {
                            marks.query.pop_back();
                            if (!marks.query.empty() && marks.query.back() >= 0xD800 && marks.query.back() < 0xDC00)
                                marks.query.pop_back();
                            runSearch(false);
                        }
                        break;
                    }
                }
                if (ctrl && k == SDLK_F) {
                    searching = true;
                    SDL_StartTextInput(win);
                    dirty = true;
                } else if (k == SDLK_F3) {
                    step(shift);
                } else if (ctrl && k == SDLK_C) {
                    copySelection();
                } else if (ctrl && k == SDLK_A) {
                    marks.selA = view::documentStart(doc.view->doc);
                    marks.selB = view::documentEnd(doc.view->doc);
                    dirty = true;
                } else if (searching) {
                    // 打った文字は SDL_EVENT_TEXT_INPUT で受ける
                } else if (k == SDLK_ESCAPE) {
                    if (marks.hasSelection()) {
                        marks.selA.reset();
                        marks.selB.reset();
                        dirty = true;
                    } else {
                        running = false;
                    }
                } else if (k == SDLK_Q) running = false;
                else if (k == SDLK_BACKSPACE || ((mod & SDL_KMOD_ALT) && k == SDLK_LEFT)) {
                    if (!history.empty()) {
                        v.scrollY = history.back();
                        history.pop_back();
                        v.clamp(doc);
                        dirty = true;
                    }
                }
                else if (k == SDLK_DOWN) scrollBy(60.0 * v.density);
                else if (k == SDLK_UP) scrollBy(-60.0 * v.density);
                else if (k == SDLK_RIGHT) scrollBy(0.0, 60.0 * v.density);
                else if (k == SDLK_LEFT) scrollBy(0.0, -60.0 * v.density);
                else if (k == SDLK_PAGEDOWN || k == SDLK_SPACE) scrollBy(page);
                else if (k == SDLK_PAGEUP) scrollBy(-page);
                else if (k == SDLK_HOME) { v.scrollY = 0.0; dirty = true; }
                else if (k == SDLK_END) { v.scrollY = v.maxScrollY(doc); dirty = true; }
                else if (k == SDLK_EQUALS || k == SDLK_PLUS || k == SDLK_KP_PLUS) setZoom(v.zoom * 1.25f, v.width * 0.5f, 0.0f);
                else if (k == SDLK_MINUS || k == SDLK_KP_MINUS) setZoom(v.zoom / 1.25f, v.width * 0.5f, 0.0f);
                else if (k == SDLK_0 || k == SDLK_KP_0) setZoom(1.0f, v.width * 0.5f, 0.0f);
                else if (k == SDLK_F) setZoom(v.width / (doc.pageWidth * v.density * 96.0f / 72.0f), 0.0f, 0.0f);
                else if (k == SDLK_T) { v.tiles = !v.tiles; dirty = true; }
                else if (k == SDLK_W) {
                    LoadOptions next = lo;
                    next.widthPt = 0.0f;
                    next.pageWidthPt = v.width / v.scale();
                    relayout(next);
                }
                else if (k == SDLK_R) relayout(lo);
                break;
            }
            default: break;
            }
            if (dirty) continue;   // たまったイベントを先に処理する
        }
        if (!dirty) continue;
        if (v.tiles) {
            tiles.setParams(doc.view, v.width, v.scale(), v.dx(doc));
            last = tiles.compose(v.devTop(), v.height, buf);
        } else {
            last = renderDirect(raster, doc, v, buf);
        }
        drawMarks(buf, v, doc, marks);
        const auto t0 = Clock::now();
        SDL_UpdateTexture(tex, nullptr, buf.data(), v.width * 4);
        SDL_RenderClear(ren);
        SDL_RenderTexture(ren, tex, nullptr, nullptr);
        SDL_RenderPresent(ren);
        lastUpload = msSince(t0);
        dirty = false;
        const std::string name = pathString(std::filesystem::u8path(doc.path).filename());
        std::string status;
        if (searching || !marks.query.empty()) {
            status = "検索: " + text::utf16ToUtf8(marks.query) + (searching ? "▏" : "") + " — " +
                     (marks.hits.empty() ? std::string("当たり無し")
                                         : std::to_string(marks.current + 1) + " / " + std::to_string(marks.hits.size()));
        } else if (!hoverHref.empty()) {
            status = hoverHref;
        } else {
            const std::string mode =
                v.tiles ? "タイル" + (last.tilesWaited ? "（待ち " + std::to_string(last.tilesWaited) + " 枚）" : std::string())
                        : "直接 " + std::to_string(last.blocks) + " ブロック";
            char buf2[160];
            std::snprintf(buf2, sizeof(buf2), "%.1f ms＋転送 %.1f ms（%s）", last.ms, lastUpload, mode.c_str());
            status = buf2;
        }
        char title[1024];
        std::snprintf(title, sizeof(title), "md_viewer — %s — %.0f%% — %s", name.c_str(), v.zoom * 100.0f, status.c_str());
        SDL_SetWindowTitle(win, title);
    }
    if (tex) SDL_DestroyTexture(tex);
    SDL_DestroyCursor(hand);
    SDL_DestroyCursor(ibeam);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

int run(int argc, char** argv) {
    std::string input, snapshot, find, gotoName;
    LoadOptions lo;
    // ビューワーではリンクを色付きの下線にし、URL を脚注に落とさない（--set で上書きできる）
    lo.overrides.set("links", Value::makeString("none"));
    lo.overrides.set("link_color", Value::makeString("#1a5fb4"));
    float zoom = 1.0f;
    double scroll = 0.0;
    bool doBench = false, useTiles = true;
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
        } else if (a == "--no-tiles") {
            useTiles = false;
        } else if (a == "--bench") {
            doBench = true;
        } else if (a == "--view") {
            const std::string s = need("--view");
            if (std::sscanf(s.c_str(), "%dx%d", &viewW, &viewH) != 2) throw std::runtime_error("--view needs WxH");
        } else if (a == "--find") {
            find = need("--find");
        } else if (a == "--goto") {
            gotoName = need("--goto");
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
    std::printf("%s: 変換 %.0f ms、組版（連続モード）%.0f ms、索引 %.0f ms。要素 %zu、ブロック %zu（注のブロック %zu）、"
                "高さ %.0f pt、幅 %.0f pt\n",
                input.c_str(), doc.convertMs, doc.layoutMs, doc.indexMs, doc.items, doc.blocks, doc.notesBlocks,
                doc.contentHeight, doc.pageWidth);
    if (doc.tallLayoutMs >= 0.0) std::printf("  比較: 縦長の 1 ページ（ページモード）で組むと %.0f ms\n", doc.tallLayoutMs);

    View v;
    v.zoom = zoom;
    v.tiles = useTiles;
    v.width = viewW;
    v.height = viewH;
    if (doBench) {
        bench(doc, v);
        return 0;
    }
    Marks marks;
    marks.query = text::utf8ToUtf16(find);
    if (!snapshot.empty()) {
        v.scrollY = scroll;
        v.clamp(doc);
        if (!gotoName.empty()) {
            const auto y = view::anchorPosition(doc.view->doc, gotoName);
            if (!y) throw std::runtime_error("no such anchor: " + gotoName);
            v.scrollY = *y - 12.0;
            v.clamp(doc);
        }
        if (!marks.query.empty()) {
            marks.hits = view::findText(doc.view->doc, marks.query);
            std::printf("検索「%s」: %zu 件\n", find.c_str(), marks.hits.size());
            revealHit(v, doc, marks);
        }
        std::vector<uint32_t> buf;
        FrameStats st;
        if (v.tiles) {
            TileCache tiles;
            tiles.setParams(doc.view, v.width, v.scale(), v.dx(doc));
            st = tiles.compose(v.devTop(), v.height, buf, false);
        } else {
            backend::RasterRenderer r;
            st = renderDirect(r, doc, v, buf);
        }
        drawMarks(buf, v, doc, marks);
        backend::Bitmap bmp;
        bmp.width = v.width;
        bmp.height = v.height;
        bmp.argb = std::move(buf);
        if (!backend::savePng(bmp, snapshot)) throw std::runtime_error("cannot write " + snapshot);
        std::printf("%s: %.1f ms\n", snapshot.c_str(), st.ms);
        return 0;
    }
    return runWindow(std::move(doc), v, lo, std::move(marks));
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
