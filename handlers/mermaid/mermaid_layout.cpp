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
 * レイアウトは常に「層が下へ進む」空間で行い、最後に LR / RL / BT へ写す。
 */

#include "mermaid_model.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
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

struct LNode {
    float w = 0.0f, h = 0.0f;   ///< レイアウト空間（w = 層に沿う方向、h = 層を進む方向）
    int rank = 0;
    int order = 0;
    float x = 0.0f, y = 0.0f;
    bool dummy = false;
};

struct Seg {
    int u, v;       ///< u は rank r、v は rank r+1
    float weight;
};

} // namespace

FlowLayout layoutFlowchart(const Flowchart& chart, const MeasureFn& measure, const FlowLayoutOptions& optIn) {
    FlowLayoutOptions opt = optIn;
    const float fs = opt.fontSize;
    if (opt.nodeSep <= 0.0f) opt.nodeSep = fs * 2.5f;
    if (opt.rankSep <= 0.0f) opt.rankSep = fs * 2.5f;
    if (opt.edgeSep <= 0.0f) opt.edgeSep = fs * 0.8f;
    if (opt.padX <= 0.0f) opt.padX = fs;
    if (opt.padY <= 0.0f) opt.padY = fs * 0.6f;

    const bool horizontal = chart.dir == FlowDir::LR || chart.dir == FlowDir::RL;
    const int N = static_cast<int>(chart.nodes.size());
    const int E = static_cast<int>(chart.edges.size());

    FlowLayout out;
    out.nodes.resize(N);
    out.edges.resize(E);

    // --- 大きさ ---
    std::vector<Size> phys(N);
    for (int i = 0; i < N; ++i) {
        const FlowNode& n = chart.nodes[i];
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
                auto& [u, k] = stack.back();
                if (k < outEdges[u].size()) {
                    const int e = outEdges[u][k++];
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
    std::vector<int> rank(N, 0);
    {
        std::vector<std::vector<int>> ins(N), outs(N);
        for (size_t k = 0; k < dag.size(); ++k) {
            outs[dag[k].a].push_back(static_cast<int>(k));
            ins[dag[k].b].push_back(static_cast<int>(k));
        }
        std::vector<int> indeg(N);
        for (int i = 0; i < N; ++i) indeg[i] = static_cast<int>(ins[i].size());
        std::vector<int> queue;
        for (int i = 0; i < N; ++i) if (indeg[i] == 0) queue.push_back(i);
        for (size_t q = 0; q < queue.size(); ++q) {
            const int u = queue[q];
            for (int k : outs[u]) {
                const DEdge& d = dag[k];
                rank[d.b] = std::max(rank[d.b], rank[u] + d.minlen);
                if (--indeg[d.b] == 0) queue.push_back(d.b);
            }
        }
        // 座標降下: 辺の長さの和を減らす（実行可能範囲に制限した中央値へ）
        for (int it = 0; it < 8; ++it) {
            bool moved = false;
            for (int i = 0; i < N; ++i) {
                if (ins[i].empty() && outs[i].empty()) continue;
                int lo = std::numeric_limits<int>::min(), hi = std::numeric_limits<int>::max();
                std::vector<int> want;
                for (int k : ins[i]) {
                    lo = std::max(lo, rank[dag[k].a] + dag[k].minlen);
                    want.push_back(rank[dag[k].a] + dag[k].minlen);
                }
                for (int k : outs[i]) {
                    hi = std::min(hi, rank[dag[k].b] - dag[k].minlen);
                    want.push_back(rank[dag[k].b] - dag[k].minlen);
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
        int mn = 0;
        if (N > 0) mn = *std::min_element(rank.begin(), rank.end());
        for (int& r : rank) r -= mn;
    }

    // --- 3. ダミー挿入 ---
    std::vector<LNode> nodes(N);
    for (int i = 0; i < N; ++i) {
        const Size ls = toLayout(phys[i]);
        nodes[i].w = ls.w + 2.0f * loopExtra[i];
        nodes[i].h = ls.h;
        nodes[i].rank = rank[i];
    }
    std::vector<Seg> segs;
    std::vector<std::vector<int>> chains(E);    // a → b の順のノード列
    std::vector<int> labelNode(E, -1);
    for (const DEdge& d : dag) {
        std::vector<int>& ch = chains[d.edge];
        ch.push_back(d.a);
        const int ra = rank[d.a], rb = rank[d.b];
        const int mid = ra + (rb - ra) / 2;
        const bool real = chart.edges[d.edge].style != LineStyle::Invisible;
        int prev = d.a;
        for (int r = ra + 1; r < rb; ++r) {
            LNode dn;
            dn.dummy = true;
            dn.rank = r;
            if (r == mid && out.edges[d.edge].hasLabel) {
                const Size ls = toLayout(labelSize[d.edge]);
                dn.w = ls.w;
                dn.h = ls.h;
                labelNode[d.edge] = static_cast<int>(nodes.size());
            }
            nodes.push_back(dn);
            const int id = static_cast<int>(nodes.size()) - 1;
            const bool prevDummy = nodes[prev].dummy;
            segs.push_back({prev, id, real ? (prevDummy ? 8.0f : 2.0f) : 0.5f});
            ch.push_back(id);
            prev = id;
        }
        segs.push_back({prev, d.b, real ? (nodes[prev].dummy ? 2.0f : 1.0f) : 0.5f});
        ch.push_back(d.b);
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
            if (seen[s] || nodes[s].dummy) continue;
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
    }
    auto renumber = [&]() {
        for (auto& L : layers)
            for (size_t k = 0; k < L.size(); ++k) nodes[L[k]].order = static_cast<int>(k);
    };
    renumber();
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
        std::vector<std::pair<float, int>> key;
        for (int u : layers[r]) {
            float sum = 0.0f;
            int n = 0;
            for (int k : useUp ? up[u] : down[u]) {
                sum += static_cast<float>(nodes[useUp ? segs[k].u : segs[k].v].order);
                ++n;
            }
            key.push_back({n ? sum / n : static_cast<float>(nodes[u].order), u});
        }
        std::stable_sort(key.begin(), key.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        for (size_t k = 0; k < key.size(); ++k) {
            layers[r][k] = key[k].second;
            nodes[key[k].second].order = static_cast<int>(k);
        }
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
        // 隣接交換
        for (int pass = 0; pass < 8; ++pass) {
            bool improved = false;
            for (int r = 0; r <= maxRank; ++r) {
                for (size_t k = 0; k + 1 < layers[r].size(); ++k) {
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
    {
        std::vector<float> rankH(maxRank + 1, 0.0f);
        for (const LNode& n : nodes) rankH[n.rank] = std::max(rankH[n.rank], n.h);
        std::vector<float> ry(maxRank + 1, 0.0f);
        for (int r = 0; r <= maxRank; ++r)
            ry[r] = r == 0 ? rankH[0] * 0.5f : ry[r - 1] + rankH[r - 1] * 0.5f + opt.rankSep * 0.5f + rankH[r] * 0.5f;
        for (LNode& n : nodes) n.y = ry[n.rank];
    }
    // 層に沿う方向
    auto sep = [&](int a, int b) {
        const LNode& na = nodes[a];
        const LNode& nb = nodes[b];
        const float gap = (na.dummy || nb.dummy) ? opt.edgeSep : opt.nodeSep;
        return (na.w + nb.w) * 0.5f + gap;
    };
    for (auto& L : layers) {
        float x = 0.0f;
        for (size_t k = 0; k < L.size(); ++k) {
            if (k > 0) x += sep(L[k - 1], L[k]);
            nodes[L[k]].x = x;
        }
    }
    for (int it = 0; it < 24; ++it) {
        const bool downward = it % 2 == 0;
        for (int step = 0; step <= maxRank; ++step) {
            const int r = downward ? step : maxRank - step;
            auto& L = layers[r];
            if (L.empty()) continue;
            std::vector<float> t(L.size()), w(L.size());
            float off = 0.0f;
            for (size_t k = 0; k < L.size(); ++k) {
                if (k > 0) off += sep(L[k - 1], L[k]);
                const int u = L[k];
                float sum = 0.0f, wsum = 0.0f;
                for (int s : up[u]) { sum += segs[s].weight * nodes[segs[s].u].x; wsum += segs[s].weight; }
                for (int s : down[u]) { sum += segs[s].weight * nodes[segs[s].v].x; wsum += segs[s].weight; }
                const float target = wsum > 0.0f ? sum / wsum : nodes[u].x;
                t[k] = target - off;
                w[k] = wsum > 0.0f ? wsum : 1e-3f;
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
    for (int i = 0; i < N; ++i) {
        const Point c = toPhys(nodes[i].x, nodes[i].y);
        out.nodes[i].box = Rect{c.x - phys[i].w * 0.5f, c.y - phys[i].h * 0.5f, phys[i].w, phys[i].h};
        out.nodes[i].rank = nodes[i].rank;
        out.nodes[i].order = nodes[i].order;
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
        pe.points = std::move(pts);
        if (pe.hasLabel && labelNode[e] >= 0) {
            const Point c = toPhys(nodes[labelNode[e]].x, nodes[labelNode[e]].y);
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
    if (!bb.valid()) return out;
    const float margin = fs * 0.4f;
    const float dx = margin - bb.x0, dy = margin - bb.y0;
    for (PlacedNode& n : out.nodes) { n.box.x += dx; n.box.y += dy; }
    for (PlacedEdge& e : out.edges) {
        for (Point& p : e.points) { p.x += dx; p.y += dy; }
        e.labelBox.x += dx;
        e.labelBox.y += dy;
    }
    out.size = Size{bb.x1 - bb.x0 + 2 * margin, bb.y1 - bb.y0 + 2 * margin};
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
