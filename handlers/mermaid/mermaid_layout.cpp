/**
 * mermaid_layout.cpp — flowchart の層状配置（Sugiyama）と sequenceDiagram の配置
 *
 * flowchart（dagre と同じ骨組み）:
 *   1. 閉路除去     … 定義順の DFS で後退辺を反転する
 *   2. 層割り当て   … 最長路で初期化し、各ノードを「入辺・出辺の長さの和」が減る層へ動かす座標降下。
 *                     ラベルを辺の中央の層に置けるよう、最小長は 2 倍で組む（実ノードは偶数の層）
 *   3. ダミー挿入   … 2 層以上をまたぐ辺は層ごとにダミーを置く。中央のダミーがラベルの箱になる
 *   4. 交差削減     … 重心法の上下スイープ（最良を保持）＋隣接交換
 *   5. 座標決め     … 層ごとに「隣接ノードの重み付き平均」へ寄せる。順序と間隔の制約つき最小二乗は
 *                     間隔をずらした変数の単調回帰（PAV）で厳密に解ける。上下に交互に反復する
 *   6. 経路         … ダミーの中心を制御点にし、両端をノードの枠で切る（描画は B スプライン）
 * subgraph（dagre の compound graph 相当を簡略化）:
 *   - 見出しを subgraph の中の頂点として、中のノードの 1 層上（入れ子は 2 層上）に来るよう層割り当てに辺を足す
 *   - subgraph がまたがる層ごとに左右の境界ダミーを置き、並べ替えは「subgraph の中身が層の中で連続する」木の順で行う
 *     （外のノードは境界の外に出る）。座標決めの後半で境界を最左・最右へ強く引き、枠を長方形にする
 * レイアウトは常に「層が下へ進む」空間で行い、最後に LR / RL / BT へ写す。
 */

#include "mermaid_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <numeric>

namespace typeset::handlers::mermaid {

namespace {

constexpr float kPi = 3.14159265358979f;

Rect unite(const Rect& a, const Rect& b) {
    if (a.w <= 0.0f && a.h <= 0.0f && a.x == 0.0f && a.y == 0.0f) return b;
    const float x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    const float x1 = std::max(a.right(), b.right()), y1 = std::max(a.bottom(), b.bottom());
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

struct Bounds {
    float x0 = std::numeric_limits<float>::max(), y0 = std::numeric_limits<float>::max();
    float x1 = std::numeric_limits<float>::lowest(), y1 = std::numeric_limits<float>::lowest();
    void add(Point p) {
        x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
    }
    void add(const Rect& r) {
        add(Point{r.x, r.y});
        add(Point{r.right(), r.bottom()});
    }
    bool valid() const { return x1 >= x0; }
};

/// 重み付き単調回帰（非減少）。pool adjacent violators
std::vector<float> isotonic(const std::vector<float>& t, const std::vector<float>& w) {
    struct Block { float sum, weight; int count; };
    std::vector<Block> blocks;
    for (size_t i = 0; i < t.size(); ++i) {
        blocks.push_back(Block{t[i] * w[i], w[i], 1});
        while (blocks.size() >= 2) {
            Block& b = blocks[blocks.size() - 1];
            Block& a = blocks[blocks.size() - 2];
            if (a.sum / a.weight <= b.sum / b.weight) break;
            a.sum += b.sum;
            a.weight += b.weight;
            a.count += b.count;
            blocks.pop_back();
        }
    }
    std::vector<float> out;
    out.reserve(t.size());
    for (const Block& b : blocks)
        for (int k = 0; k < b.count; ++k) out.push_back(b.sum / b.weight);
    return out;
}

/// 物理の大きさ（文字の箱 tw×th から）
Size shapeSize(NodeShape shape, Size text, float px, float py) {
    const float tw = text.w, th = text.h;
    switch (shape) {
    case NodeShape::Rect:
    case NodeShape::Round:
        return Size{tw + 2 * px, th + 2 * py};
    case NodeShape::Subroutine:
        return Size{tw + 2 * px + py * 1.6f, th + 2 * py};
    case NodeShape::Stadium: {
        const float h = th + 2 * py;
        return Size{tw + h + px * 0.5f, h};
    }
    case NodeShape::Cylinder: {
        const float w = tw + 2 * px;
        const float ry = std::min(w * 0.1f, py * 1.2f);
        return Size{w, th + 2 * py + 2 * ry};
    }
    case NodeShape::Circle: {
        const float d = std::sqrt(tw * tw + th * th) + py;
        return Size{d, d};
    }
    case NodeShape::DoubleCircle: {
        const float d = std::sqrt(tw * tw + th * th) + py * 2.0f;
        return Size{d, d};
    }
    case NodeShape::Diamond:
        return Size{2.0f * (tw + px), 2.0f * (th + py)};
    case NodeShape::Hexagon: {
        const float h = th + 2 * py;
        return Size{tw + 2 * px + h * 0.6f, h};
    }
    case NodeShape::Parallelogram:
    case NodeShape::ParallelogramAlt:
    case NodeShape::Trapezoid:
    case NodeShape::TrapezoidAlt: {
        const float h = th + 2 * py;
        return Size{tw + 2 * px + h, h};
    }
    case NodeShape::Flag: {
        const float h = th + 2 * py;
        return Size{tw + 2 * px + h * 0.3f, h};
    }
    }
    return Size{tw + 2 * px, th + 2 * py};
}

/// p から dir の半直線が線分 a-b に当たる位置（半直線のパラメータ）。当たらなければ負
float raySegment(Point p, Point dir, Point a, Point b) {
    const float ex = b.x - a.x, ey = b.y - a.y;
    const float den = dir.x * ey - dir.y * ex;
    if (std::fabs(den) < 1e-9f) return -1.0f;
    const float wx = a.x - p.x, wy = a.y - p.y;
    const float t = (wx * ey - wy * ex) / den;
    const float u = (wx * dir.y - wy * dir.x) / den;
    if (u < -1e-5f || u > 1.0f + 1e-5f) return -1.0f;
    return t;
}

} // namespace

std::vector<Point> nodeOutline(NodeShape shape, const Rect& r, int circleSegments) {
    std::vector<Point> pts;
    const float x = r.x, y = r.y, w = r.w, h = r.h;
    switch (shape) {
    case NodeShape::Circle:
    case NodeShape::DoubleCircle: {
        const float cx = x + w * 0.5f, cy = y + h * 0.5f;
        for (int k = 0; k < circleSegments; ++k) {
            const float a = 2.0f * kPi * k / circleSegments;
            pts.push_back({cx + std::cos(a) * w * 0.5f, cy + std::sin(a) * h * 0.5f});
        }
        break;
    }
    case NodeShape::Stadium: {
        const float rr = h * 0.5f;
        const int n = std::max(4, circleSegments / 4);
        for (int k = 0; k <= n; ++k) {       // 右の半円（上 → 下）
            const float a = -kPi * 0.5f + kPi * k / n;
            pts.push_back({x + w - rr + std::cos(a) * rr, y + rr + std::sin(a) * rr});
        }
        for (int k = 0; k <= n; ++k) {       // 左の半円（下 → 上）
            const float a = kPi * 0.5f + kPi * k / n;
            pts.push_back({x + rr + std::cos(a) * rr, y + rr + std::sin(a) * rr});
        }
        break;
    }
    case NodeShape::Diamond:
        pts = {{x + w * 0.5f, y}, {x + w, y + h * 0.5f}, {x + w * 0.5f, y + h}, {x, y + h * 0.5f}};
        break;
    case NodeShape::Hexagon: {
        const float in = h * 0.3f;
        pts = {{x + in, y}, {x + w - in, y}, {x + w, y + h * 0.5f}, {x + w - in, y + h}, {x + in, y + h}, {x, y + h * 0.5f}};
        break;
    }
    case NodeShape::Parallelogram: {
        const float s = h * 0.5f;
        pts = {{x + s, y}, {x + w, y}, {x + w - s, y + h}, {x, y + h}};
        break;
    }
    case NodeShape::ParallelogramAlt: {
        const float s = h * 0.5f;
        pts = {{x, y}, {x + w - s, y}, {x + w, y + h}, {x + s, y + h}};
        break;
    }
    case NodeShape::Trapezoid: {
        const float s = h * 0.5f;
        pts = {{x + s, y}, {x + w - s, y}, {x + w, y + h}, {x, y + h}};
        break;
    }
    case NodeShape::TrapezoidAlt: {
        const float s = h * 0.5f;
        pts = {{x, y}, {x + w, y}, {x + w - s, y + h}, {x + s, y + h}};
        break;
    }
    case NodeShape::Flag: {
        const float n = h * 0.3f;
        pts = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, {x + n, y + h * 0.5f}};
        break;
    }
    default:
        pts = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
        break;
    }
    return pts;
}

Point clipToNode(NodeShape shape, const Rect& box, Point toward) {
    const Point c{box.x + box.w * 0.5f, box.y + box.h * 0.5f};
    Point dir{toward.x - c.x, toward.y - c.y};
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    if (len < 1e-6f) return c;
    dir.x /= len;
    dir.y /= len;
    if (shape == NodeShape::Circle || shape == NodeShape::DoubleCircle) {
        // 楕円（箱に内接）
        const float a = box.w * 0.5f, b = box.h * 0.5f;
        const float t = 1.0f / std::sqrt((dir.x * dir.x) / (a * a) + (dir.y * dir.y) / (b * b));
        return {c.x + dir.x * t, c.y + dir.y * t};
    }
    const std::vector<Point> poly = nodeOutline(shape, box, 256);   // 競技場の半円は細かく
    float best = std::numeric_limits<float>::max();
    for (size_t k = 0; k < poly.size(); ++k) {
        const float t = raySegment(c, dir, poly[k], poly[(k + 1) % poly.size()]);
        if (t > 0.0f && t < best) best = t;
    }
    if (best == std::numeric_limits<float>::max()) return c;
    return {c.x + dir.x * best, c.y + dir.y * best};
}

//------------------------------------------------------------------------------
// flowchart
//------------------------------------------------------------------------------

namespace {

enum class LKind : uint8_t { Real, Dummy, Label, BorderL, BorderR };

struct LNode {
    float w = 0.0f, h = 0.0f;   ///< レイアウト空間（w = 層に沿う方向、h = 層を進む方向）
    int rank = 0;
    int order = 0;
    float x = 0.0f, y = 0.0f;
    LKind kind = LKind::Real;
    int cluster = -1;           ///< 属する subgraph（ダミーは両端の共通の祖先）
    bool dummy() const { return kind == LKind::Dummy; }
    bool border() const { return kind == LKind::BorderL || kind == LKind::BorderR; }
};

struct Seg {
    int u, v;       ///< u は rank r、v は rank r+1
    float weight;
};

/// c が anc の子孫（または同じ）か。anc = -1 は最上位（すべてを含む）
bool within(const std::vector<FlowCluster>& cl, int c, int anc) {
    if (anc < 0) return true;
    for (; c >= 0; c = cl[c].parent)
        if (c == anc) return true;
    return false;
}

/// 共通の祖先の subgraph（無ければ -1）
int commonCluster(const std::vector<FlowCluster>& cl, int a, int b) {
    for (int x = a; x >= 0; x = cl[x].parent)
        if (within(cl, b, x)) return x;
    return -1;
}

/// x（c の真の子孫）を含む c の直接の子
int childOf(const std::vector<FlowCluster>& cl, int c, int x) {
    while (x >= 0 && cl[x].parent != c) x = cl[x].parent;
    return x;
}

/// 線分 a-b が矩形の辺を横切る位置（a からのパラメータ。first なら最小、そうでなければ最大。無ければ -1）
float segRectCross(Point a, Point b, const Rect& r, bool first) {
    float best = -1.0f;
    auto consider = [&](float t, bool ok) {
        if (!ok || t < 0.0f || t > 1.0f) return;
        if (best < 0.0f || (first ? t < best : t > best)) best = t;
    };
    const float dx = b.x - a.x, dy = b.y - a.y;
    if (std::fabs(dx) > 1e-9f) {
        for (float xe : {r.x, r.right()}) {
            const float t = (xe - a.x) / dx;
            const float y = a.y + dy * t;
            consider(t, y >= r.y - 1e-4f && y <= r.bottom() + 1e-4f);
        }
    }
    if (std::fabs(dy) > 1e-9f) {
        for (float ye : {r.y, r.bottom()}) {
            const float t = (ye - a.y) / dy;
            const float x = a.x + dx * t;
            consider(t, x >= r.x - 1e-4f && x <= r.right() + 1e-4f);
        }
    }
    return best;
}

bool insideRect(Point p, const Rect& r) {
    return p.x > r.x + 1e-4f && p.x < r.right() - 1e-4f && p.y > r.y + 1e-4f && p.y < r.bottom() - 1e-4f;
}

} // namespace

namespace {

/// subgraph を入れ子のまま 1 つの層状配置で組む（向きは chart.dir だけ）
FlowLayout layoutFlat(const Flowchart& chart, const MeasureFn& measure, const FlowLayoutOptions& optIn) {
    FlowLayoutOptions opt = optIn;
    const float fs = opt.fontSize;
    if (opt.nodeSep <= 0.0f) opt.nodeSep = fs * 2.5f;
    if (opt.rankSep <= 0.0f) opt.rankSep = fs * 2.5f;
    if (opt.edgeSep <= 0.0f) opt.edgeSep = fs * 0.8f;
    if (opt.padX <= 0.0f) opt.padX = fs;
    if (opt.padY <= 0.0f) opt.padY = fs * 0.6f;
    if (opt.clusterPad <= 0.0f) opt.clusterPad = fs * 0.8f;

    const bool horizontal = chart.dir == FlowDir::LR || chart.dir == FlowDir::RL;
    const int N = static_cast<int>(chart.nodes.size());
    const int E = static_cast<int>(chart.edges.size());
    const int C = static_cast<int>(chart.clusters.size());
    const std::vector<FlowCluster>& cl = chart.clusters;

    FlowLayout out;
    out.nodes.resize(N);
    out.edges.resize(E);
    out.clusters.resize(C);

    // --- 大きさ ---
    std::vector<Size> phys(N);
    for (int i = 0; i < N; ++i) {
        const FlowNode& n = chart.nodes[i];
        if (n.fixedSize.w > 0.0f) {
            phys[i] = n.fixedSize;
            continue;
        }
        const Size ts = measure(n.label);
        out.nodes[i].textSize = ts;
        phys[i] = shapeSize(n.shape, ts, opt.padX, opt.padY);
    }
    std::vector<Size> labelSize(E);
    const float labelPad = fs * 0.25f;
    for (int e = 0; e < E; ++e) {
        const FlowEdge& ed = chart.edges[e];
        if (!ed.label.empty() && ed.style != LineStyle::Invisible) {
            const Size ts = measure(ed.label);
            labelSize[e] = Size{ts.w + 2 * labelPad, ts.h + labelPad};
            out.edges[e].hasLabel = true;
        }
    }
    auto toLayout = [&](Size s) { return horizontal ? Size{s.h, s.w} : s; };

    // subgraph: 中身（子孫のノード）があるものだけ組む
    std::vector<bool> hasContent(C, false);
    for (int i = 0; i < N; ++i)
        for (int c = chart.nodes[i].cluster; c >= 0; c = cl[c].parent) hasContent[c] = true;
    std::vector<Size> clusterLabel(C);
    for (int c = 0; c < C; ++c)
        if (hasContent[c]) {
            const Size ts = cl[c].label.empty() ? Size{0.0f, fs * 0.5f} : measure(cl[c].label);
            clusterLabel[c] = Size{ts.w + 2 * labelPad, ts.h + labelPad};
        }

    // 自分への辺は層の外で扱う（ノードの層に沿う方向の幅を広げておく）
    std::vector<float> loopExtra(N, 0.0f);
    const float loopReach = fs * 1.8f;
    for (int e = 0; e < E; ++e) {
        const FlowEdge& ed = chart.edges[e];
        if (ed.from != ed.to) continue;
        out.edges[e].selfLoop = true;
        const Size lab = toLayout(labelSize[e]);
        loopExtra[ed.from] = std::max(loopExtra[ed.from], loopReach + (out.edges[e].hasLabel ? lab.w + fs * 0.3f : 0.0f));
    }

    // --- 1. 閉路除去 ---
    std::vector<std::vector<int>> outEdges(N);
    for (int e = 0; e < E; ++e)
        if (chart.edges[e].from != chart.edges[e].to) outEdges[chart.edges[e].from].push_back(e);
    std::vector<bool> reversed(E, false);
    {
        std::vector<int> state(N, 0);
        for (int s = 0; s < N; ++s) {
            if (state[s]) continue;
            std::vector<std::pair<int, size_t>> stack{{s, 0}};
            state[s] = 1;
            while (!stack.empty()) {
                const int u = stack.back().first;
                const size_t k = stack.back().second;
                if (k < outEdges[u].size()) {
                    ++stack.back().second;
                    const int e = outEdges[u][k];
                    const int v = chart.edges[e].to;
                    if (state[v] == 1) reversed[e] = true;
                    else if (state[v] == 0) {
                        state[v] = 1;
                        stack.push_back({v, 0});
                    }
                } else {
                    state[u] = 2;
                    stack.pop_back();
                }
            }
        }
    }
    struct DEdge { int a, b, minlen, edge; };
    std::vector<DEdge> dag;
    for (int e = 0; e < E; ++e) {
        const FlowEdge& ed = chart.edges[e];
        if (ed.from == ed.to) continue;
        const int a = reversed[e] ? ed.to : ed.from;
        const int b = reversed[e] ? ed.from : ed.to;
        dag.push_back({a, b, 2 * std::max(1, ed.length), e});
        out.edges[e].reversed = reversed[e];
    }

    // --- 2. 層割り当て ---
    // 頂点: 実ノード 0..N-1 と、subgraph の見出し N..N+C-1（中のノードの 1 層上に来るよう辺を張る）
    const int R = N + C;
    struct REdge { int a, b, minlen; };
    std::vector<REdge> redges;
    for (const DEdge& d : dag) redges.push_back({d.a, d.b, d.minlen});
    for (int i = 0; i < N; ++i) {
        const int c = chart.nodes[i].cluster;
        if (c >= 0) redges.push_back({N + c, i, 1});
    }
    for (int c = 0; c < C; ++c)
        if (hasContent[c] && cl[c].parent >= 0) redges.push_back({N + cl[c].parent, N + c, 2});
    std::vector<int> rank(R, 0);
    {
        std::vector<std::vector<int>> ins(R), outs(R);
        for (size_t k = 0; k < redges.size(); ++k) {
            outs[redges[k].a].push_back(static_cast<int>(k));
            ins[redges[k].b].push_back(static_cast<int>(k));
        }
        std::vector<int> indeg(R);
        for (int i = 0; i < R; ++i) indeg[i] = static_cast<int>(ins[i].size());
        std::vector<int> queue;
        for (int i = 0; i < R; ++i) if (indeg[i] == 0) queue.push_back(i);
        for (size_t q = 0; q < queue.size(); ++q) {
            const int u = queue[q];
            for (int k : outs[u]) {
                const REdge& d = redges[k];
                rank[d.b] = std::max(rank[d.b], rank[u] + d.minlen);
                if (--indeg[d.b] == 0) queue.push_back(d.b);
            }
        }
        // 座標降下: 辺の長さの和を減らす（実行可能範囲に制限した中央値へ）
        for (int it = 0; it < 8; ++it) {
            bool moved = false;
            for (int i = 0; i < R; ++i) {
                if (ins[i].empty() && outs[i].empty()) continue;
                int lo = std::numeric_limits<int>::min(), hi = std::numeric_limits<int>::max();
                std::vector<int> want;
                for (int k : ins[i]) {
                    lo = std::max(lo, rank[redges[k].a] + redges[k].minlen);
                    want.push_back(rank[redges[k].a] + redges[k].minlen);
                }
                for (int k : outs[i]) {
                    hi = std::min(hi, rank[redges[k].b] - redges[k].minlen);
                    want.push_back(rank[redges[k].b] - redges[k].minlen);
                }
                std::sort(want.begin(), want.end());
                int r = want[(want.size() - 1) / 2];
                r = std::max(lo, std::min(hi, r));
                if (r != rank[i]) {
                    rank[i] = r;
                    moved = true;
                }
            }
            if (!moved) break;
        }
        int mn = std::numeric_limits<int>::max();
        for (int i = 0; i < R; ++i)
            if (i < N || hasContent[i - N]) mn = std::min(mn, rank[i]);
        if (mn == std::numeric_limits<int>::max()) mn = 0;
        for (int& r : rank) r -= mn;
    }

    // --- 3. レイアウトの頂点（実ノード・見出し・ダミー・枠の境界） ---
    std::vector<LNode> nodes(N);
    for (int i = 0; i < N; ++i) {
        const Size ls = toLayout(phys[i]);
        nodes[i].w = ls.w + 2.0f * loopExtra[i];
        nodes[i].h = ls.h;
        nodes[i].rank = rank[i];
        nodes[i].cluster = chart.nodes[i].cluster;
    }
    std::vector<int> labelNode(C, -1);
    for (int c = 0; c < C; ++c) {
        if (!hasContent[c]) continue;
        LNode ln;
        ln.kind = LKind::Label;
        ln.cluster = c;
        ln.rank = rank[N + c];
        const Size ls = toLayout(clusterLabel[c]);
        ln.w = ls.w;
        ln.h = ls.h;
        labelNode[c] = static_cast<int>(nodes.size());
        nodes.push_back(ln);
    }
    std::vector<Seg> segs;
    std::vector<std::vector<int>> chains(E);    // a → b の順のノード列
    std::vector<int> edgeLabelNode(E, -1);
    for (const DEdge& d : dag) {
        std::vector<int>& ch = chains[d.edge];
        ch.push_back(d.a);
        const int ra = rank[d.a], rb = rank[d.b];
        const int mid = ra + (rb - ra) / 2;
        const bool real = chart.edges[d.edge].style != LineStyle::Invisible;
        const int owner = commonCluster(cl, chart.nodes[d.a].cluster, chart.nodes[d.b].cluster);
        int prev = d.a;
        for (int r = ra + 1; r < rb; ++r) {
            LNode dn;
            dn.kind = LKind::Dummy;
            dn.rank = r;
            dn.cluster = owner;
            if (r == mid && out.edges[d.edge].hasLabel) {
                const Size ls = toLayout(labelSize[d.edge]);
                dn.w = ls.w;
                dn.h = ls.h;
                edgeLabelNode[d.edge] = static_cast<int>(nodes.size());
            }
            nodes.push_back(dn);
            const int id = static_cast<int>(nodes.size()) - 1;
            const bool prevDummy = nodes[prev].dummy();
            segs.push_back({prev, id, real ? (prevDummy ? 8.0f : 2.0f) : 0.5f});
            ch.push_back(id);
            prev = id;
        }
        segs.push_back({prev, d.b, real ? (nodes[prev].dummy() ? 2.0f : 1.0f) : 0.5f});
        ch.push_back(d.b);
    }
    // subgraph の層の範囲（見出しの層から、子孫の最も深い層まで）と左右の境界
    std::vector<int> cMin(C, 0), cMax(C, -1);
    for (int c = 0; c < C; ++c)
        if (hasContent[c]) cMin[c] = cMax[c] = rank[N + c];
    for (const LNode& n : nodes) {
        if (n.kind != LKind::Real && n.kind != LKind::Label) continue;
        for (int c = n.cluster; c >= 0; c = cl[c].parent) cMax[c] = std::max(cMax[c], n.rank);
    }
    std::vector<std::vector<int>> borderL(C), borderR(C);   // 層順
    for (int c = 0; c < C; ++c) {
        if (!hasContent[c]) continue;
        for (int r = cMin[c]; r <= cMax[c]; ++r) {
            for (LKind k : {LKind::BorderL, LKind::BorderR}) {
                LNode b;
                b.kind = k;
                b.cluster = c;
                b.rank = r;
                nodes.push_back(b);
                (k == LKind::BorderL ? borderL : borderR)[c].push_back(static_cast<int>(nodes.size()) - 1);
            }
        }
    }
    const int M = static_cast<int>(nodes.size());
    int maxRank = 0;
    for (const LNode& n : nodes) maxRank = std::max(maxRank, n.rank);
    std::vector<std::vector<int>> down(M), up(M);   // segs の番号
    for (size_t k = 0; k < segs.size(); ++k) {
        down[segs[k].u].push_back(static_cast<int>(k));
        up[segs[k].v].push_back(static_cast<int>(k));
    }

    // --- 4. 交差削減 ---
    std::vector<std::vector<int>> layers(maxRank + 1);
    {
        std::vector<bool> seen(M, false);
        for (int s = 0; s < M; ++s) {
            if (seen[s] || nodes[s].dummy() || nodes[s].border()) continue;
            std::vector<int> stack{s};
            while (!stack.empty()) {
                const int u = stack.back();
                stack.pop_back();
                if (seen[u]) continue;
                seen[u] = true;
                layers[nodes[u].rank].push_back(u);
                for (auto it = down[u].rbegin(); it != down[u].rend(); ++it) {
                    const int v = segs[*it].v;
                    if (!seen[v]) stack.push_back(v);
                }
            }
        }
        for (int s = 0; s < M; ++s)
            if (!seen[s]) layers[nodes[s].rank].push_back(s);
    }
    auto renumber = [&]() {
        for (auto& L : layers)
            for (size_t k = 0; k < L.size(); ++k) nodes[L[k]].order = static_cast<int>(k);
    };
    renumber();

    // subgraph の中身が層の中で連続するように並べる（木の各段で、子の塊と直下のノードを鍵の順に）
    std::function<std::vector<int>(int, const std::vector<int>&, const std::vector<float>&)> arrange =
        [&](int c, const std::vector<int>& members, const std::vector<float>& key) {
            int left = -1, right = -1;
            struct Entry { float key; float tie; std::vector<int> nodes; };
            std::vector<Entry> entries;
            std::map<int, std::vector<int>> groups;
            for (int u : members) {
                const LNode& n = nodes[u];
                if (n.border() && n.cluster == c) {
                    (n.kind == LKind::BorderL ? left : right) = u;
                } else if (n.cluster == c) {
                    entries.push_back({key[u], static_cast<float>(n.order), {u}});
                } else {
                    groups[childOf(cl, c, n.cluster)].push_back(u);
                }
            }
            for (auto& [child, g] : groups) {
                float sum = 0.0f, tie = 1e9f;
                int n = 0;
                for (int u : g) {
                    tie = std::min(tie, static_cast<float>(nodes[u].order));
                    if (!nodes[u].border()) { sum += key[u]; ++n; }
                }
                entries.push_back({n ? sum / n : tie, tie, arrange(child, g, key)});
            }
            std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
                return a.key < b.key || (a.key == b.key && a.tie < b.tie);
            });
            std::vector<int> res;
            if (left >= 0) res.push_back(left);
            for (const Entry& e : entries) res.insert(res.end(), e.nodes.begin(), e.nodes.end());
            if (right >= 0) res.push_back(right);
            return res;
        };
    std::vector<float> key(M, 0.0f);
    auto applyArrange = [&](int r) {
        layers[r] = arrange(-1, layers[r], key);
        for (size_t k = 0; k < layers[r].size(); ++k) nodes[layers[r][k]].order = static_cast<int>(k);
    };
    if (C > 0) {
        for (int u = 0; u < M; ++u) key[u] = static_cast<float>(nodes[u].order);
        for (int r = 0; r <= maxRank; ++r) applyArrange(r);
    }

    auto layerCrossings = [&](int r) {     // r と r+1 の間
        int c = 0;
        std::vector<std::pair<int, int>> es;
        for (int u : layers[r])
            for (int k : down[u]) es.push_back({nodes[u].order, nodes[segs[k].v].order});
        for (size_t a = 0; a < es.size(); ++a)
            for (size_t b = a + 1; b < es.size(); ++b)
                if ((es[a].first - es[b].first) * (es[a].second - es[b].second) < 0) ++c;
        return c;
    };
    auto totalCrossings = [&]() {
        int c = 0;
        for (int r = 0; r < maxRank; ++r) c += layerCrossings(r);
        return c;
    };
    auto sweep = [&](int r, bool useUp) {
        for (int u : layers[r]) {
            float sum = 0.0f;
            int n = 0;
            for (int k : useUp ? up[u] : down[u]) {
                sum += static_cast<float>(nodes[useUp ? segs[k].u : segs[k].v].order);
                ++n;
            }
            key[u] = n ? sum / n : static_cast<float>(nodes[u].order);
        }
        applyArrange(r);
    };
    {
        int best = totalCrossings();
        auto bestLayers = layers;
        for (int it = 0; it < opt.crossingIterations && best > 0; ++it) {
            if (it % 2 == 0) for (int r = 1; r <= maxRank; ++r) sweep(r, true);
            else for (int r = maxRank - 1; r >= 0; --r) sweep(r, false);
            const int c = totalCrossings();
            if (c < best) {
                best = c;
                bestLayers = layers;
            }
        }
        layers = bestLayers;
        renumber();
        // 隣接交換（同じ subgraph の直下どうしだけ。境界は動かさない）
        for (int pass = 0; pass < 8; ++pass) {
            bool improved = false;
            for (int r = 0; r <= maxRank; ++r) {
                for (size_t k = 0; k + 1 < layers[r].size(); ++k) {
                    const LNode& a = nodes[layers[r][k]];
                    const LNode& b = nodes[layers[r][k + 1]];
                    if (a.border() || b.border() || a.cluster != b.cluster) continue;
                    auto local = [&]() {
                        return (r > 0 ? layerCrossings(r - 1) : 0) + (r < maxRank ? layerCrossings(r) : 0);
                    };
                    const int before = local();
                    std::swap(layers[r][k], layers[r][k + 1]);
                    nodes[layers[r][k]].order = static_cast<int>(k);
                    nodes[layers[r][k + 1]].order = static_cast<int>(k + 1);
                    if (local() < before) {
                        improved = true;
                    } else {
                        std::swap(layers[r][k], layers[r][k + 1]);
                        nodes[layers[r][k]].order = static_cast<int>(k);
                        nodes[layers[r][k + 1]].order = static_cast<int>(k + 1);
                    }
                }
            }
            if (!improved) break;
        }
        out.crossings = totalCrossings();
    }

    // --- 5. 座標 ---
    // 層を進む方向
    std::vector<float> rankH(maxRank + 1, 0.0f), ry(maxRank + 1, 0.0f);
    {
        for (const LNode& n : nodes) rankH[n.rank] = std::max(rankH[n.rank], n.h);
        // その層で終わる subgraph の枠の下の余白（入れ子で同じ層に終わると積み重なる）を層の間に足す
        std::vector<int> endDepth(maxRank + 1, 0);
        for (int c = 0; c < C; ++c) {
            if (!hasContent[c]) continue;
            int d = 0;
            for (int k = c; k >= 0 && cMax[k] == cMax[c]; k = cl[k].parent) ++d;
            endDepth[cMax[c]] = std::max(endDepth[cMax[c]], d);
        }
        for (int r = 0; r <= maxRank; ++r)
            ry[r] = r == 0 ? rankH[0] * 0.5f
                           : ry[r - 1] + rankH[r - 1] * 0.5f + opt.rankSep * 0.5f + rankH[r] * 0.5f +
                                 opt.clusterPad * static_cast<float>(endDepth[r - 1]);
        for (LNode& n : nodes) n.y = ry[n.rank];
    }
    // 層に沿う方向
    auto sep = [&](int a, int b) {
        const LNode& na = nodes[a];
        const LNode& nb = nodes[b];
        float gap;
        if (na.kind == LKind::BorderL || nb.kind == LKind::BorderR) gap = opt.clusterPad;          // 枠の内側
        else if (na.kind == LKind::BorderR || nb.kind == LKind::BorderL) gap = opt.nodeSep * 0.5f; // 枠の外側
        else gap = (na.dummy() || nb.dummy()) ? opt.edgeSep : opt.nodeSep;
        return (na.w + nb.w) * 0.5f + gap;
    };
    for (auto& L : layers) {
        float x = 0.0f;
        for (size_t k = 0; k < L.size(); ++k) {
            if (k > 0) x += sep(L[k - 1], L[k]);
            nodes[L[k]].x = x;
        }
    }
    // 見出しは直下のメンバー（ノードと子の見出し）の平均へ寄せる（線が無いので、放っておくと初期位置に残る）
    std::vector<std::vector<int>> labelMembers(C);
    for (int u = 0; u < M; ++u) {
        const LNode& n = nodes[u];
        if (n.kind == LKind::Real && n.cluster >= 0) labelMembers[n.cluster].push_back(u);
        if (n.kind == LKind::Label && cl[n.cluster].parent >= 0) labelMembers[cl[n.cluster].parent].push_back(u);
    }
    const int iterations = C > 0 ? 32 : 24;
    std::vector<float> clusterLeft(C), clusterRight(C);
    for (int it = 0; it < iterations; ++it) {
        const bool downward = it % 2 == 0;
        // 枠の左右の目標: 各層で境界の内側の最初・最後の要素に密着する位置を、subgraph がまたがる全層で最も外側に取る
        // （境界どうしから目標を決めると、一度外へ押された境界が戻らない）
        for (int c = 0; c < C; ++c) {
            if (!hasContent[c]) continue;
            clusterLeft[c] = std::numeric_limits<float>::max();
            clusterRight[c] = std::numeric_limits<float>::lowest();
            for (size_t k = 0; k < borderL[c].size(); ++k) {
                const int bl = borderL[c][k], br = borderR[c][k];
                const auto& L = layers[nodes[bl].rank];
                const int ol = nodes[bl].order, orr = nodes[br].order;
                if (orr - ol < 2) continue;
                clusterLeft[c] = std::min(clusterLeft[c], nodes[L[ol + 1]].x - sep(bl, L[ol + 1]));
                clusterRight[c] = std::max(clusterRight[c], nodes[L[orr - 1]].x + sep(L[orr - 1], br));
            }
        }
        for (int step = 0; step <= maxRank; ++step) {
            const int r = downward ? step : maxRank - step;
            auto& L = layers[r];
            if (L.empty()) continue;
            std::vector<float> t(L.size()), w(L.size());
            float off = 0.0f;
            for (size_t k = 0; k < L.size(); ++k) {
                if (k > 0) off += sep(L[k - 1], L[k]);
                const int u = L[k];
                const LNode& n = nodes[u];
                float target = n.x, weight = 1e-3f;
                if (n.border()) {
                    if (clusterLeft[n.cluster] <= clusterRight[n.cluster]) {
                        target = n.kind == LKind::BorderL ? clusterLeft[n.cluster] : clusterRight[n.cluster];
                        // 外の線のダミー（重み 8〜16）に押されて層ごとにずれると枠が外のノードに掛かるので、十分重くする。
                        // 目標は中身から決めるので、重くしても境界が外へ逃げることはない
                        weight = 1000.0f;
                    }
                } else if (n.kind == LKind::Label) {
                    const auto& mem = labelMembers[n.cluster];
                    if (!mem.empty()) {
                        float sum = 0.0f;
                        for (int v : mem) sum += nodes[v].x;
                        target = sum / static_cast<float>(mem.size());
                        weight = 1.0f;
                    }
                } else {
                    float sum = 0.0f, wsum = 0.0f;
                    for (int s : up[u]) { sum += segs[s].weight * nodes[segs[s].u].x; wsum += segs[s].weight; }
                    for (int s : down[u]) { sum += segs[s].weight * nodes[segs[s].v].x; wsum += segs[s].weight; }
                    if (wsum > 0.0f) {
                        target = sum / wsum;
                        weight = wsum;
                    }
                }
                t[k] = target - off;
                w[k] = weight;
            }
            const std::vector<float> fit = isotonic(t, w);
            off = 0.0f;
            for (size_t k = 0; k < L.size(); ++k) {
                if (k > 0) off += sep(L[k - 1], L[k]);
                nodes[L[k]].x = fit[k] + off;
            }
        }
    }

    // --- 6. 物理座標へ ---
    auto toPhys = [&](float x, float y) -> Point {
        switch (chart.dir) {
        case FlowDir::TB: return {x, y};
        case FlowDir::BT: return {x, -y};
        case FlowDir::LR: return {y, x};
        case FlowDir::RL: return {-y, x};
        }
        return {x, y};
    };
    auto rectToPhys = [&](float x0, float y0, float x1, float y1) {
        const Point a = toPhys(x0, y0), b = toPhys(x1, y1);
        return Rect{std::min(a.x, b.x), std::min(a.y, b.y), std::fabs(b.x - a.x), std::fabs(b.y - a.y)};
    };
    for (int i = 0; i < N; ++i) {
        const Point c = toPhys(nodes[i].x, nodes[i].y);
        out.nodes[i].box = Rect{c.x - phys[i].w * 0.5f, c.y - phys[i].h * 0.5f, phys[i].w, phys[i].h};
        out.nodes[i].rank = nodes[i].rank;
        out.nodes[i].order = nodes[i].order;
    }
    // subgraph の枠（レイアウト空間で求めてから写す。子から先に）
    {
        std::vector<int> depth(C, 0);
        for (int c = 0; c < C; ++c)
            for (int p = cl[c].parent; p >= 0; p = cl[p].parent) ++depth[c];
        std::vector<int> byDepth(C);
        std::iota(byDepth.begin(), byDepth.end(), 0);
        std::stable_sort(byDepth.begin(), byDepth.end(), [&](int a, int b) { return depth[a] > depth[b]; });
        std::vector<float> bottom(C, std::numeric_limits<float>::lowest());
        std::vector<float> lx0(C), lx1(C), ly0(C);
        for (int c : byDepth) {
            if (!hasContent[c]) continue;
            float x0 = std::numeric_limits<float>::max(), x1 = std::numeric_limits<float>::lowest();
            for (int b : borderL[c]) x0 = std::min(x0, nodes[b].x);
            for (int b : borderR[c]) x1 = std::max(x1, nodes[b].x);
            const LNode& lab = nodes[labelNode[c]];
            const float y0 = lab.y - lab.h * 0.5f - opt.clusterPad * 0.3f;
            float y1 = lab.y + lab.h * 0.5f;
            for (int i = 0; i < N; ++i)
                if (within(cl, chart.nodes[i].cluster, c) && chart.nodes[i].cluster >= 0)
                    y1 = std::max(y1, nodes[i].y + nodes[i].h * 0.5f);
            for (int k = 0; k < C; ++k)
                if (k != c && hasContent[k] && within(cl, k, c)) y1 = std::max(y1, bottom[k]);
            y1 += opt.clusterPad;
            bottom[c] = y1;
            lx0[c] = x0;
            lx1[c] = x1;
            ly0[c] = y0;
            PlacedCluster& pc = out.clusters[c];
            pc.empty = false;
            pc.box = rectToPhys(x0, y0, x1, y1);
            const Size ls = clusterLabel[c];
            Point lc;
            if (horizontal) {
                const Point p = toPhys(lab.x, lab.y);
                lc = Point{p.x, pc.box.y + opt.clusterPad * 0.3f + ls.h * 0.5f};
            } else {
                lc = toPhys((x0 + x1) * 0.5f, lab.y);
            }
            pc.labelBox = Rect{lc.x - ls.w * 0.5f, lc.y - ls.h * 0.5f, ls.w, ls.h};
        }
    }
    for (int e = 0; e < E; ++e) {
        const FlowEdge& ed = chart.edges[e];
        PlacedEdge& pe = out.edges[e];
        if (pe.selfLoop) {
            // ノードの層に沿う正の側（TB なら右）へ出て戻る
            const LNode& n = nodes[ed.from];
            const float half = (n.w - 2.0f * loopExtra[ed.from]) * 0.5f;
            const float reach = loopReach;
            const Point p1 = toPhys(n.x + half + reach, n.y - n.h * 0.45f);
            const Point p2 = toPhys(n.x + half + reach, n.y + n.h * 0.45f);
            const NodeShape sh = chart.nodes[ed.from].shape;
            const Rect& box = out.nodes[ed.from].box;
            pe.points = {clipToNode(sh, box, p1), p1, p2, clipToNode(sh, box, p2)};
            if (pe.hasLabel) {
                const Size ls = toLayout(labelSize[e]);
                const Point c = toPhys(n.x + half + reach + fs * 0.3f + ls.w * 0.5f, n.y);
                pe.labelBox = Rect{c.x - labelSize[e].w * 0.5f, c.y - labelSize[e].h * 0.5f, labelSize[e].w, labelSize[e].h};
            }
            continue;
        }
        std::vector<int> ch = chains[e];
        if (reversed[e]) std::reverse(ch.begin(), ch.end());
        std::vector<Point> pts;
        for (int id : ch) pts.push_back(toPhys(nodes[id].x, nodes[id].y));
        const int a = ed.from, b = ed.to;
        pts.front() = clipToNode(chart.nodes[a].shape, out.nodes[a].box, pts[1]);
        pts.back() = clipToNode(chart.nodes[b].shape, out.nodes[b].box, pts[pts.size() - 2]);
        // subgraph への線は枠で切る（from 側は最初に枠を出る所、to 側は最後に枠へ入る所）
        if (ed.fromCluster >= 0 && !out.clusters[ed.fromCluster].empty) {
            const Rect& box = out.clusters[ed.fromCluster].box;
            for (size_t k = 0; k + 1 < pts.size(); ++k) {
                if (!insideRect(pts[k], box) || insideRect(pts[k + 1], box)) continue;
                const float t = segRectCross(pts[k], pts[k + 1], box, false);
                if (t < 0.0f) break;
                const Point hit{pts[k].x + (pts[k + 1].x - pts[k].x) * t, pts[k].y + (pts[k + 1].y - pts[k].y) * t};
                pts.erase(pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(k + 1));
                pts.insert(pts.begin(), hit);
                break;
            }
        }
        if (ed.toCluster >= 0 && !out.clusters[ed.toCluster].empty) {
            const Rect& box = out.clusters[ed.toCluster].box;
            for (size_t k = pts.size() - 1; k > 0; --k) {
                if (!insideRect(pts[k], box) || insideRect(pts[k - 1], box)) continue;
                const float t = segRectCross(pts[k - 1], pts[k], box, true);
                if (t < 0.0f) break;
                const Point hit{pts[k - 1].x + (pts[k].x - pts[k - 1].x) * t, pts[k - 1].y + (pts[k].y - pts[k - 1].y) * t};
                pts.resize(k);
                pts.push_back(hit);
                break;
            }
        }
        pe.points = std::move(pts);
        if (pe.hasLabel && edgeLabelNode[e] >= 0) {
            const Point c = toPhys(nodes[edgeLabelNode[e]].x, nodes[edgeLabelNode[e]].y);
            pe.labelBox = Rect{c.x - labelSize[e].w * 0.5f, c.y - labelSize[e].h * 0.5f, labelSize[e].w, labelSize[e].h};
        }
    }

    // --- 外接と原点合わせ ---
    Bounds bb;
    for (const PlacedNode& n : out.nodes) bb.add(n.box);
    for (const PlacedEdge& e : out.edges) {
        for (const Point& p : e.points) bb.add(p);
        if (e.hasLabel) bb.add(e.labelBox);
    }
    for (const PlacedCluster& c : out.clusters)
        if (!c.empty) bb.add(c.box);
    if (!bb.valid()) return out;
    const float margin = fs * 0.4f;
    const float dx = margin - bb.x0, dy = margin - bb.y0;
    for (PlacedNode& n : out.nodes) { n.box.x += dx; n.box.y += dy; }
    for (PlacedEdge& e : out.edges) {
        for (Point& p : e.points) { p.x += dx; p.y += dy; }
        e.labelBox.x += dx;
        e.labelBox.y += dy;
    }
    for (PlacedCluster& c : out.clusters) {
        if (c.empty) continue;
        c.box.x += dx; c.box.y += dy;
        c.labelBox.x += dx; c.labelBox.y += dy;
    }
    out.size = Size{bb.x1 - bb.x0 + 2 * margin, bb.y1 - bb.y0 + 2 * margin};
    return out;
}

} // namespace

/**
 * subgraph の direction: 中の向きが外と違い、枠をまたぐ線（subgraph 自身への線を除く）が無い subgraph は
 * 別に組み、外側ではその大きさの代理のノード 1 つとして組んでから中身をはめ込む（mermaid と同じ条件）。
 * 枠をまたぐ線があれば direction は無視して外の向きで組む
 */
FlowLayout layoutFlowchart(const Flowchart& chart, const MeasureFn& measure, const FlowLayoutOptions& opt) {
    const int N = static_cast<int>(chart.nodes.size());
    const int C = static_cast<int>(chart.clusters.size());
    const std::vector<FlowCluster>& cl = chart.clusters;
    auto inside = [&](int nodeCluster, int c) {
        for (int k = nodeCluster; k >= 0; k = cl[k].parent)
            if (k == c) return true;
        return false;
    };
    // 実効の向き
    std::vector<FlowDir> eff(C);
    for (int c = 0; c < C; ++c) {
        std::vector<int> chain;
        for (int k = c; k >= 0; k = cl[k].parent) chain.push_back(k);
        FlowDir d = chart.dir;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it)
            if (cl[*it].dir) d = *cl[*it].dir;
        eff[c] = d;
    }
    // たたむ subgraph（たたむ祖先を持たない一番外側だけ）
    std::vector<bool> collapse(C, false);
    for (int c = 0; c < C; ++c) {
        if (!cl[c].dir) continue;
        const FlowDir outer = cl[c].parent >= 0 ? eff[cl[c].parent] : chart.dir;
        if (*cl[c].dir == outer) continue;
        bool any = false, crossing = false;
        for (int i = 0; i < N; ++i)
            if (inside(chart.nodes[i].cluster, c)) any = true;
        for (const FlowEdge& e : chart.edges) {
            const bool a = inside(chart.nodes[e.from].cluster, c), b = inside(chart.nodes[e.to].cluster, c);
            if (a == b) continue;
            if ((a && e.fromCluster == c) || (b && e.toCluster == c)) continue;
            crossing = true;
        }
        if (any && !crossing) collapse[c] = true;
    }
    for (int c = 0; c < C; ++c)
        for (int k = cl[c].parent; k >= 0 && collapse[c]; k = cl[k].parent)
            if (collapse[k]) collapse[c] = false;
    if (std::find(collapse.begin(), collapse.end(), true) == collapse.end()) return layoutFlat(chart, measure, opt);

    const float fs = opt.fontSize;
    const float pad = opt.clusterPad > 0.0f ? opt.clusterPad : fs * 0.8f;
    const float labelPad = fs * 0.25f;
    auto ownerCollapsed = [&](int nodeCluster) {
        for (int k = nodeCluster; k >= 0; k = cl[k].parent)
            if (collapse[k]) return k;
        return -1;
    };

    // 外側の図: たたんだ subgraph の中身を代理のノードに置き換える
    Flowchart outer;
    outer.dir = chart.dir;
    std::vector<int> clusterMap(C, -1);
    for (int c = 0; c < C; ++c) {
        if (collapse[c] || ownerCollapsed(cl[c].parent) >= 0) continue;
        FlowCluster oc = cl[c];
        clusterMap[c] = static_cast<int>(outer.clusters.size());
        outer.clusters.push_back(oc);
    }
    for (FlowCluster& oc : outer.clusters)
        if (oc.parent >= 0) oc.parent = clusterMap[oc.parent];
    std::vector<int> nodeMap(N, -1);
    for (int i = 0; i < N; ++i) {
        if (ownerCollapsed(chart.nodes[i].cluster) >= 0) continue;
        FlowNode n = chart.nodes[i];
        if (n.cluster >= 0) n.cluster = clusterMap[n.cluster];
        nodeMap[i] = static_cast<int>(outer.nodes.size());
        outer.nodes.push_back(n);
    }
    struct Sub {
        int cluster;
        int proxy;
        std::vector<int> nodes;     // 元の番号
        std::vector<int> edges;
        std::vector<int> clusters;  // 子孫の subgraph（元の番号）
        FlowLayout lay;
        Size label;
        Point offset;               // 中身の左上（外側の図の座標）
    };
    std::vector<Sub> subs;
    std::vector<int> subOf(C, -1);
    for (int c = 0; c < C; ++c) {
        if (!collapse[c]) continue;
        Sub sb;
        sb.cluster = c;
        Flowchart inner;
        inner.dir = *cl[c].dir;
        std::vector<int> innerCluster(C, -1);
        for (int k = 0; k < C; ++k)
            if (k != c && inside(k, c)) {
                FlowCluster ic = cl[k];
                innerCluster[k] = static_cast<int>(inner.clusters.size());
                sb.clusters.push_back(k);
                inner.clusters.push_back(ic);
            }
        for (FlowCluster& ic : inner.clusters) ic.parent = ic.parent == c ? -1 : innerCluster[ic.parent];
        std::vector<int> innerNode(N, -1);
        for (int i = 0; i < N; ++i)
            if (inside(chart.nodes[i].cluster, c)) {
                FlowNode n = chart.nodes[i];
                n.cluster = n.cluster == c ? -1 : innerCluster[n.cluster];
                innerNode[i] = static_cast<int>(inner.nodes.size());
                sb.nodes.push_back(i);
                inner.nodes.push_back(n);
            }
        for (size_t e = 0; e < chart.edges.size(); ++e) {
            const FlowEdge& ed = chart.edges[e];
            if (innerNode[ed.from] < 0 || innerNode[ed.to] < 0) continue;
            if (ed.fromCluster == c || ed.toCluster == c) continue;
            FlowEdge ie = ed;
            ie.from = innerNode[ed.from];
            ie.to = innerNode[ed.to];
            if (ie.fromCluster >= 0) ie.fromCluster = innerCluster[ie.fromCluster];
            if (ie.toCluster >= 0) ie.toCluster = innerCluster[ie.toCluster];
            sb.edges.push_back(static_cast<int>(e));
            inner.edges.push_back(ie);
        }
        sb.lay = layoutFlowchart(inner, measure, opt);  // 入れ子の direction は再帰で
        const Size ts = cl[c].label.empty() ? Size{0.0f, fs * 0.5f} : measure(cl[c].label);
        sb.label = Size{ts.w + 2 * labelPad, ts.h + labelPad};
        FlowNode proxy;
        proxy.id = cl[c].id;
        proxy.shaped = true;
        proxy.cluster = cl[c].parent >= 0 ? clusterMap[cl[c].parent] : -1;
        proxy.fixedSize = Size{std::max(sb.lay.size.w + pad, sb.label.w + 2 * pad),
                               pad * 0.3f + sb.label.h + sb.lay.size.h + pad * 0.5f};
        sb.proxy = static_cast<int>(outer.nodes.size());
        outer.nodes.push_back(proxy);
        subOf[c] = static_cast<int>(subs.size());
        subs.push_back(std::move(sb));
    }
    std::vector<int> outerEdge(chart.edges.size(), -1);
    for (size_t e = 0; e < chart.edges.size(); ++e) {
        const FlowEdge& ed = chart.edges[e];
        const int ca = ownerCollapsed(chart.nodes[ed.from].cluster), cb = ownerCollapsed(chart.nodes[ed.to].cluster);
        if (ca >= 0 && ca == cb) continue;  // 中の線
        FlowEdge oe = ed;
        oe.from = ca >= 0 ? subs[subOf[ca]].proxy : nodeMap[ed.from];
        oe.to = cb >= 0 ? subs[subOf[cb]].proxy : nodeMap[ed.to];
        if (ca >= 0) oe.fromCluster = -1;   // 代理の枠そのものが subgraph の枠
        else if (oe.fromCluster >= 0) oe.fromCluster = clusterMap[oe.fromCluster];
        if (cb >= 0) oe.toCluster = -1;
        else if (oe.toCluster >= 0) oe.toCluster = clusterMap[oe.toCluster];
        outerEdge[e] = static_cast<int>(outer.edges.size());
        outer.edges.push_back(oe);
    }
    const FlowLayout ol = layoutFlat(outer, measure, opt);

    FlowLayout out;
    out.nodes.resize(N);
    out.edges.resize(chart.edges.size());
    out.clusters.resize(C);
    out.size = ol.size;
    out.crossings = ol.crossings;
    for (int i = 0; i < N; ++i)
        if (nodeMap[i] >= 0) out.nodes[i] = ol.nodes[nodeMap[i]];
    for (int c = 0; c < C; ++c)
        if (clusterMap[c] >= 0) out.clusters[c] = ol.clusters[clusterMap[c]];
    for (size_t e = 0; e < chart.edges.size(); ++e)
        if (outerEdge[e] >= 0) out.edges[e] = ol.edges[outerEdge[e]];
    auto shift = [](Rect r, Point d) { return Rect{r.x + d.x, r.y + d.y, r.w, r.h}; };
    for (Sub& sb : subs) {
        const Rect box = ol.nodes[sb.proxy].box;
        PlacedCluster& pc = out.clusters[sb.cluster];
        pc.empty = false;
        pc.box = box;
        pc.labelBox = Rect{box.x + (box.w - sb.label.w) * 0.5f, box.y + pad * 0.3f, sb.label.w, sb.label.h};
        const Point d{box.x + (box.w - sb.lay.size.w) * 0.5f, box.y + pad * 0.3f + sb.label.h};
        for (size_t k = 0; k < sb.nodes.size(); ++k) {
            PlacedNode pn = sb.lay.nodes[k];
            pn.box = shift(pn.box, d);
            out.nodes[sb.nodes[k]] = pn;
        }
        for (size_t k = 0; k < sb.clusters.size(); ++k) {
            PlacedCluster c = sb.lay.clusters[k];
            c.box = shift(c.box, d);
            c.labelBox = shift(c.labelBox, d);
            out.clusters[sb.clusters[k]] = c;
        }
        for (size_t k = 0; k < sb.edges.size(); ++k) {
            PlacedEdge pe = sb.lay.edges[k];
            for (Point& p : pe.points) { p.x += d.x; p.y += d.y; }
            pe.labelBox = shift(pe.labelBox, d);
            out.edges[sb.edges[k]] = pe;
        }
        out.crossings += sb.lay.crossings;
    }
    return out;
}

//------------------------------------------------------------------------------
// sequenceDiagram
//------------------------------------------------------------------------------

SequenceLayout layoutSequence(const SequenceDiagram& d, const MeasureFn& measure, const SeqLayoutOptions& optIn) {
    SeqLayoutOptions opt = optIn;
    const float fs = opt.fontSize;
    if (opt.actorMargin <= 0.0f) opt.actorMargin = fs * 3.0f;
    if (opt.boxPadX <= 0.0f) opt.boxPadX = fs;
    if (opt.boxPadY <= 0.0f) opt.boxPadY = fs * 0.7f;
    if (opt.minBoxWidth <= 0.0f) opt.minBoxWidth = fs * 7.0f;
    if (opt.messageGap <= 0.0f) opt.messageGap = fs * 0.8f;

    const int P = static_cast<int>(d.participants.size());
    SequenceLayout out;
    out.participants.resize(P);

    const float actorFigure = fs * 2.6f;    // actor の人形の高さ
    std::vector<float> boxW(P);
    float topH = 0.0f;
    for (int i = 0; i < P; ++i) {
        const Size ts = measure(d.participants[i].label);
        out.participants[i].textSize = ts;
        boxW[i] = std::max(ts.w + 2 * opt.boxPadX, d.participants[i].actor ? ts.w + fs : opt.minBoxWidth);
        const float h = d.participants[i].actor ? actorFigure + ts.h + fs * 0.3f : ts.h + 2 * opt.boxPadY;
        topH = std::max(topH, h);
    }

    // --- 生命線の x: 隣どうしの最小間隔＋メッセージ・注記が求める間隔（i < j の差の下限） ---
    std::vector<std::vector<std::pair<int, float>>> need(P);    // need[j] = (i, 最小差)
    for (int i = 1; i < P; ++i) need[i].push_back({i - 1, (boxW[i - 1] + boxW[i]) * 0.5f + opt.actorMargin});
    std::vector<Size> evSize(d.events.size());
    float extraRight = 0.0f, extraLeft = 0.0f;
    const float loopW = fs * 2.0f;
    for (size_t k = 0; k < d.events.size(); ++k) {
        const SeqEvent& e = d.events[k];
        if (e.kind == SeqEventKind::Message || e.kind == SeqEventKind::Note || e.kind == SeqEventKind::FrameStart ||
            e.kind == SeqEventKind::FrameElse) {
            evSize[k] = e.text.empty() ? Size{0.0f, 0.0f} : measure(e.text);
        }
        if (e.kind == SeqEventKind::Message) {
            const int a = std::min(e.from, e.to), b = std::max(e.from, e.to);
            if (a != b) {
                need[b].push_back({a, evSize[k].w + fs * 2.0f});
            } else {
                const float w = std::max(loopW, evSize[k].w) + fs * 1.5f;
                if (a + 1 < P) need[a + 1].push_back({a, w});
                else extraRight = std::max(extraRight, w);
            }
        } else if (e.kind == SeqEventKind::Note) {
            const float nw = evSize[k].w + 2 * opt.boxPadX * 0.6f;
            if (e.placement == 1) {
                if (e.from + 1 < P) need[e.from + 1].push_back({e.from, nw + fs * 1.2f});
                else extraRight = std::max(extraRight, nw + fs);
            } else if (e.placement == 0) {
                if (e.from > 0) need[e.from].push_back({e.from - 1, nw + fs * 1.2f});
                else extraLeft = std::max(extraLeft, nw + fs);
            }
        }
    }
    std::vector<float> x(P, 0.0f);
    for (int j = 0; j < P; ++j) {
        x[j] = j == 0 ? 0.0f : x[j - 1];
        for (const auto& [i, dmin] : need[j]) x[j] = std::max(x[j], x[i] + dmin);
    }
    for (int i = 0; i < P; ++i) out.participants[i].x = x[i];
    (void)extraLeft;
    (void)extraRight;

    // --- 縦方向 ---
    const float actW = fs * 0.9f;
    std::vector<std::vector<float>> active(P);  // 活性化の開始 y（入れ子）
    auto activeOffset = [&](int p, bool toRight) {
        const size_t depth = active[p].size();
        if (depth == 0) return 0.0f;
        const float o = actW * 0.5f + actW * 0.5f * static_cast<float>(depth - 1);
        return toRight ? o : -actW * 0.5f;
    };
    auto closeActivation = [&](int p, float y) {
        if (active[p].empty()) return;
        const float y0 = active[p].back();
        const float depth = static_cast<float>(active[p].size() - 1);
        active[p].pop_back();
        SeqActivation a;
        a.participant = p;
        a.box = Rect{x[p] - actW * 0.5f + depth * actW * 0.5f, y0, actW, std::max(fs * 0.5f, y - y0)};
        out.activations.push_back(a);
    };

    struct OpenFrame {
        SeqPlacedFrame f;
        Bounds content;
    };
    std::vector<OpenFrame> frames;
    auto touch = [&](const Rect& r) {
        for (OpenFrame& f : frames) f.content.add(r);
    };

    float y = topH + fs * 1.2f;
    float lastLine = y;
    int number = 0;
    const float lineH = fs * 1.25f;
    for (size_t k = 0; k < d.events.size(); ++k) {
        const SeqEvent& e = d.events[k];
        switch (e.kind) {
        case SeqEventKind::Message: {
            SeqPlacedMessage m;
            m.event = static_cast<int>(k);
            m.textSize = evSize[k];
            if (d.autonumber) m.number = ++number;
            const float th = std::max(evSize[k].h, e.text.empty() ? 0.0f : lineH);
            if (e.from == e.to) {
                m.self = true;
                const float xs = x[e.from] + activeOffset(e.from, true);
                const float textTop = y;
                y += th + fs * 0.2f;
                m.start = {xs, y};
                y += fs * 1.4f;
                m.end = {xs, y};
                m.textCenter = {xs + fs * 0.4f + evSize[k].w * 0.5f, textTop + th * 0.5f};
                touch(Rect{x[e.from] - fs * 0.8f, textTop,
                           xs - x[e.from] + fs * 0.8f + std::max(loopW, evSize[k].w + fs * 0.4f), y - textTop});
            } else {
                const bool right = e.to > e.from;
                const float textTop = y;
                y += th + fs * 0.3f;
                m.start = {x[e.from] + (right ? activeOffset(e.from, true) : -activeOffset(e.from, true) ), y};
                // 受け手の活性化が始まるのはこの線から（+ のとき）。線の端は今の活性化の縁
                const float endOff = active[e.to].empty() ? 0.0f : actW * 0.5f;
                m.end = {x[e.to] + (right ? -endOff : endOff), y};
                m.textCenter = {(x[e.from] + x[e.to]) * 0.5f, textTop + th * 0.5f};
                // 生命線（活性化の箱）の分だけ左右に余白
                touch(Rect{std::min(x[e.from], x[e.to]) - fs * 0.8f, textTop,
                           std::fabs(x[e.to] - x[e.from]) + fs * 1.6f, y - textTop});
            }
            lastLine = y;
            out.messages.push_back(m);
            if (e.activate > 0) active[e.to].push_back(y);
            else if (e.activate < 0) closeActivation(e.from, y);
            y += opt.messageGap;
            break;
        }
        case SeqEventKind::Note: {
            SeqPlacedNote n;
            n.event = static_cast<int>(k);
            n.textSize = evSize[k];
            const float padX = opt.boxPadX * 0.6f, padY = opt.boxPadY * 0.6f;
            const float w = evSize[k].w + 2 * padX, h = std::max(evSize[k].h, lineH) + 2 * padY;
            float x0;
            float width = w;
            if (e.placement == 0) x0 = x[e.from] - fs * 0.6f - w;
            else if (e.placement == 1) x0 = x[e.from] + fs * 0.6f;
            else {
                const float a = std::min(x[e.from], x[e.to]), b = std::max(x[e.from], x[e.to]);
                if (a == b) {
                    x0 = a - w * 0.5f;
                } else {
                    width = std::max(w, b - a + fs * 2.0f);
                    x0 = (a + b) * 0.5f - width * 0.5f;
                }
            }
            n.box = Rect{x0, y, width, h};
            touch(n.box);
            out.notes.push_back(n);
            y += h + opt.messageGap;
            break;
        }
        case SeqEventKind::FrameStart: {
            OpenFrame f;
            f.f.start = static_cast<int>(k);
            f.f.keywordSize = measure(e.keyword);
            f.f.labelSize = evSize[k];
            y += fs * 0.4f;
            const float tabH = std::max(f.f.keywordSize.h, lineH) + fs * 0.3f;
            f.f.labelTab = Rect{0.0f, y, f.f.keywordSize.w + fs * 1.2f, tabH};
            f.f.box = Rect{0.0f, y, 0.0f, 0.0f};
            y += tabH + fs * 0.6f;
            frames.push_back(std::move(f));
            break;
        }
        case SeqEventKind::FrameElse: {
            if (frames.empty()) break;
            y += fs * 0.2f;
            frames.back().f.sections.push_back(static_cast<int>(k));
            frames.back().f.sectionY.push_back(y);
            frames.back().f.sectionLabelSize.push_back(evSize[k]);
            y += std::max(evSize[k].h, lineH) + fs * 0.6f;
            break;
        }
        case SeqEventKind::FrameEnd: {
            if (frames.empty()) break;
            OpenFrame f = std::move(frames.back());
            frames.pop_back();
            y += fs * 0.3f;
            float x0, x1;
            if (f.content.valid()) {
                x0 = f.content.x0 - fs * 0.8f;
                x1 = f.content.x1 + fs * 0.8f;
            } else {
                x0 = x.front() - fs;
                x1 = x.back() + fs;
            }
            const float minW = f.f.labelTab.w + f.f.labelSize.w + fs * 2.0f;
            if (x1 - x0 < minW) {
                const float c = (x0 + x1) * 0.5f;
                x0 = c - minW * 0.5f;
                x1 = c + minW * 0.5f;
            }
            for (const Size& s : f.f.sectionLabelSize) {
                if (x1 - x0 < s.w + fs * 2.0f) {
                    const float c = (x0 + x1) * 0.5f;
                    x0 = c - (s.w + fs * 2.0f) * 0.5f;
                    x1 = c + (s.w + fs * 2.0f) * 0.5f;
                }
            }
            f.f.box = Rect{x0, f.f.box.y, x1 - x0, y - f.f.box.y};
            f.f.labelTab.x = x0;
            touch(f.f.box);
            out.frames.push_back(f.f);
            y += fs * 0.6f;
            break;
        }
        case SeqEventKind::Activate:
            active[e.from].push_back(lastLine);
            break;
        case SeqEventKind::Deactivate:
            closeActivation(e.from, lastLine);
            break;
        }
    }
    const float bottomY = y + fs * 0.4f;
    for (int p = 0; p < P; ++p)
        while (!active[p].empty()) closeActivation(p, bottomY);

    out.lifelineTop = topH;
    out.lifelineBottom = bottomY;
    for (int i = 0; i < P; ++i) {
        SeqPlacedParticipant& sp = out.participants[i];
        sp.top = Rect{x[i] - boxW[i] * 0.5f, 0.0f, boxW[i], topH};
        sp.bottom = Rect{x[i] - boxW[i] * 0.5f, bottomY, boxW[i], topH};
    }

    // --- 外接と原点合わせ ---
    Bounds bb;
    for (const auto& p : out.participants) { bb.add(p.top); bb.add(p.bottom); }
    for (const auto& m : out.messages) {
        bb.add(m.start);
        bb.add(m.end);
        bb.add(Rect{m.textCenter.x - m.textSize.w * 0.5f, m.textCenter.y - m.textSize.h * 0.5f, m.textSize.w, m.textSize.h});
        if (m.self) bb.add(Point{m.start.x + loopW, m.start.y});
    }
    for (const auto& n : out.notes) bb.add(n.box);
    for (const auto& f : out.frames) bb.add(f.box);
    const float margin = fs * 0.4f;
    const float dx = margin - bb.x0, dy = margin - bb.y0;
    auto mv = [&](Rect& r) { r.x += dx; r.y += dy; };
    auto mvp = [&](Point& p) { p.x += dx; p.y += dy; };
    for (auto& p : out.participants) { mv(p.top); mv(p.bottom); p.x += dx; }
    for (auto& m : out.messages) { mvp(m.start); mvp(m.end); mvp(m.textCenter); }
    for (auto& n : out.notes) mv(n.box);
    for (auto& f : out.frames) {
        mv(f.box);
        mv(f.labelTab);
        for (float& sy : f.sectionY) sy += dy;
    }
    for (auto& a : out.activations) mv(a.box);
    out.lifelineTop += dy;
    out.lifelineBottom += dy;
    out.size = Size{bb.x1 - bb.x0 + 2 * margin, bb.y1 - bb.y0 + 2 * margin};
    return out;
}

} // namespace typeset::handlers::mermaid
